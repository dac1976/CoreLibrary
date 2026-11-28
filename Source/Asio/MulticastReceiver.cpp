// This file is part of CoreLibrary containing useful reusable utility
// classes.
//
// Copyright (C) 2014 to present, Duncan Crutchley
// Contact <15799155+dac1976@users.noreply.github.com>
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU Lesser General Public License as published
// by the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License and GNU Lesser General Public License
// for more details.
//
// You should have received a copy of the GNU General Public License
// and GNU Lesser General Public License along with this program. If
// not, see <http://www.gnu.org/licenses/>.

/*!
 * \file MulticastReceiver.cpp
 * \brief File containing multicast receiver class definition.
 */

#include "Asio/MulticastReceiver.h"
#include <thread>
#include <condition_variable>
#include <mutex>
#include <boost/bind.hpp>
#include <array>
#include <stdexcept>
#include <boost/throw_exception.hpp>
#include <boost/exception/all.hpp>
#if defined(USE_SOCKET_DEBUG)
#include "DebugLogging.h"
#endif

/*! \brief The core_lib namespace. */
namespace core_lib
{
/*! \brief The asio namespace. */
namespace asio
{
/*! \brief The udp namespace. */
namespace udp
{

// ****************************************************************************
// 'class MulticastReceiver' definition
// ****************************************************************************
struct MulticastReceiver::ReceiveState
{
    struct ReceiveStorage
    {
        std::array<char, UDP_DATAGRAM_MAX_SIZE> m_receiveBuffer;
        boost_udp_t::endpoint                   m_senderEndpoint;
    };

    ReceiveState(asio_compat::io_service_t& ioService,
                 defs::connection_t const& multicastConnection, defs::str_arg_t interfaceAddress,
                 const defs::check_bytes_left_to_read_t&    checkBytesLeftToRead,
                 const defs::message_received_handler_t&    messageReceivedHandler,
                 const defs::message_received_handler_ex_t& messageReceivedHandlerEx,
                 const defs::check_bytes_left_to_read_ex_t& checkBytesLeftToReadEx)
        : m_multicastConnection(multicastConnection)
        , m_interfaceAddress(interfaceAddress)
        , m_checkBytesLeftToRead{checkBytesLeftToRead}
        , m_checkBytesLeftToReadEx{checkBytesLeftToReadEx}
        , m_messageReceivedHandler{messageReceivedHandler}
        , m_messageReceivedHandlerEx{messageReceivedHandlerEx}
        , m_strand{asio_compat::make_strand(ioService)}
        , m_socket{ioService}
        , m_storage{std::make_shared<ReceiveStorage>()}
    {
    }

    defs::connection_t m_multicastConnection;
    std::string        m_interfaceAddress;

    defs::check_bytes_left_to_read_t    m_checkBytesLeftToRead;
    defs::check_bytes_left_to_read_ex_t m_checkBytesLeftToReadEx;
    defs::message_received_handler_t    m_messageReceivedHandler;
    defs::message_received_handler_ex_t m_messageReceivedHandlerEx;
    bool                                m_useExtendedCallbacks{false};

    std::mutex              m_shutdownMutex;
    std::condition_variable m_callbackFinished;
    bool                    m_closing{false};
    bool                    m_callbackActive{false};
    std::thread::id         m_callbackThreadId{};

    asio_compat::strand_t           m_strand;
    boost_udp_t::socket             m_socket;
    std::shared_ptr<ReceiveStorage> m_storage;
};

MulticastReceiver::MulticastReceiver(
    asio_compat::io_service_t& ioService,
	defs::connection_t const& multicastConnection,
    defs::check_bytes_left_to_read_t const& checkBytesLeftToRead,
    defs::message_received_handler_t const& messageReceivedHandler,
    std::string_view interfaceAddress,
	size_t receiveBufferSize,
    defs::message_received_handler_ex_t const& messageReceivedHandlerEx,
    defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx)
    : m_state{std::make_shared<ReceiveState>(ioService, multicastConnection, interfaceAddress,
                                             checkBytesLeftToRead, messageReceivedHandler,
                                             messageReceivedHandlerEx, checkBytesLeftToReadEx)}
{
    CheckCallbacks();
    CreateMulticastSocket(receiveBufferSize);
}

MulticastReceiver::MulticastReceiver(
    defs::connection_t const& multicastConnection,
    defs::check_bytes_left_to_read_t const& checkBytesLeftToRead,
    defs::message_received_handler_t const& messageReceivedHandler,
    std::string_view interfaceAddress,
	size_t receiveBufferSize,
    defs::message_received_handler_ex_t const& messageReceivedHandlerEx,
    defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx)
    : m_ioThreadGroup{new IoServiceThreadGroup(1)}
    // One worker is sufficient because the receiver handles one datagram at a time.
    , m_state{std::make_shared<ReceiveState>(
          m_ioThreadGroup->IoService(), multicastConnection, interfaceAddress, checkBytesLeftToRead,
          messageReceivedHandler, messageReceivedHandlerEx, checkBytesLeftToReadEx)}
{
    CheckCallbacks();
    CreateMulticastSocket(receiveBufferSize);
}

MulticastReceiver::~MulticastReceiver()
{
    CloseSocket();

    if (m_ioThreadGroup)
    {
        m_ioThreadGroup->Stop();
    }
}

defs::connection_t MulticastReceiver::MulticastConnection() const
{
    return m_state->m_multicastConnection;
}

std::string MulticastReceiver::InterfaceAddress() const
{
    return m_state->m_interfaceAddress;
}

void MulticastReceiver::CloseSocket()
{
    auto&                 state = *m_state;
    boost_sys::error_code ec;

    {
        std::unique_lock<std::mutex> lock(state.m_shutdownMutex);

        if (!state.m_closing)
        {
            state.m_closing = true;
            state.m_socket.close(ec);
        }

        // If called from our own receive callback,
        // do not wait for that callback to finish.
        if (state.m_callbackThreadId != std::this_thread::get_id())
        {
            state.m_callbackFinished.wait(lock, [&state] { return !state.m_callbackActive; });
        }
    }

#if defined(USE_SOCKET_DEBUG)
    if (ec)
    {
        DEBUG_MESSAGE_EX_ERROR("Error closing socket, error reported: "
                               << ec.message()
                               << ", for connection: " << m_state->m_multicastConnection.first
                               << ":" << m_state->m_multicastConnection.second
                               << ", interface: " << m_state->m_interfaceAddress);
    }
#endif
}

void MulticastReceiver::CreateMulticastSocket(size_t receiveBufferSize)
{
    boost_udp_t::endpoint receiveEndpoint(boost_udp_t::v4(), m_state->m_multicastConnection.second);
    m_state->m_socket.open(receiveEndpoint.protocol());
    m_state->m_socket.set_option(boost_udp_t::socket::reuse_address(true));

    boost::asio::socket_base::receive_buffer_size sizeOption(static_cast<int>(receiveBufferSize));
    m_state->m_socket.set_option(sizeOption);

    m_state->m_socket.bind(receiveEndpoint);

    const boost_address_t mcastAddr =
        asio_compat::make_address(m_state->m_multicastConnection.first);

    if (!m_state->m_interfaceAddress.empty() && ("0.0.0.0" != m_state->m_interfaceAddress))
    {
        const boost_address_t listenAddr = asio_compat::make_address(m_state->m_interfaceAddress);

        m_state->m_socket.set_option(
            boost_mcast::join_group(mcastAddr.to_v4(), listenAddr.to_v4()));
    }
    else
    {
        m_state->m_socket.set_option(boost_mcast::join_group(mcastAddr));
    }

    StartAsyncRead(m_state);
}

void MulticastReceiver::StartAsyncRead(const std::shared_ptr<ReceiveState>& state)
{
    std::lock_guard<std::mutex> lock(state->m_shutdownMutex);
    if (state->m_closing)
    {
        return;
    }

    const auto                        storage = state->m_storage;
    const std::weak_ptr<ReceiveState> weakState{state};

    state->m_socket.async_receive_from(
        boost_asio::buffer(storage->m_receiveBuffer.data(), storage->m_receiveBuffer.size()),
        storage->m_senderEndpoint,
        asio_compat::wrap(
            state->m_strand,
            [weakState, storage](const boost_sys::error_code& error, size_t bytesReceived)
            {
                // Retain the buffer and sender endpoint for this operation.
                (void)storage;

                if (auto activeState = weakState.lock())
                {
                    ReadComplete(activeState, error, bytesReceived);
                }
            }));
}

void MulticastReceiver::ReadComplete(const std::shared_ptr<ReceiveState>& state,
                                     const boost_sys::error_code& error, size_t bytesReceived)
{
    {
        std::lock_guard<std::mutex> lock(state->m_shutdownMutex);
        if (state->m_closing)
        {
            return;
        }

        if (error)
        {
#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("ReadComplete called but error reported: "
                                   << error.message()
                                   << ", on connection: " << state->m_multicastConnection.first
                                   << ":" << state->m_multicastConnection.second
                                   << ", interface: " << state->m_interfaceAddress);
#endif

            return;
        }

        state->m_callbackActive   = true;
        state->m_callbackThreadId = std::this_thread::get_id();
    }

    struct CallbackScope
    {
        ReceiveState& state;

        ~CallbackScope()
        {
            {
                std::lock_guard<std::mutex> lock(state.m_shutdownMutex);

                state.m_callbackActive   = false;
                state.m_callbackThreadId = {};
            }

            state.m_callbackFinished.notify_all();
        }
    };

    const auto canDispatch = [&state]
    {
        std::lock_guard<std::mutex> lock(state->m_shutdownMutex);
        return !state->m_closing;
    };

    {
        CallbackScope callbackScope{*state};

        try
        {
            const auto&                  storage = *state->m_storage;
            const defs::char_buf_cspan_t receivedData{storage.m_receiveBuffer.data(),
                                                      bytesReceived};

            if (state->m_useExtendedCallbacks)
            {
                const auto senderAddress = storage.m_senderEndpoint.address().to_string();
                const auto senderPort    = storage.m_senderEndpoint.port();

                if (state->m_checkBytesLeftToReadEx(receivedData, senderAddress, senderPort) == 0 &&
                    canDispatch())
                {
                    state->m_messageReceivedHandlerEx(receivedData, senderAddress, senderPort);
                }
            }
            else if (state->m_checkBytesLeftToRead(receivedData) == 0 && canDispatch())
            {
                state->m_messageReceivedHandler(receivedData);
            }
        }
        catch (...)
        {
#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("Error in ReadComplete, error: "
                                   << boost::current_exception_diagnostic_information()
                                   << ", on connection: " << state->m_multicastConnection.first
                                   << ":" << state->m_multicastConnection.second
                                   << ", interface: " << state->m_interfaceAddress);
#endif
        }
    }

    try
    {
        StartAsyncRead(state);
    }
    catch (...)
    {
        {
            std::lock_guard<std::mutex> lock(state->m_shutdownMutex);

            if (!state->m_closing)
            {
                state->m_closing = true;

                boost_sys::error_code ec;
                state->m_socket.close(ec);
            }
        }

#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Failed to rearm asynchronous receive, error: "
                               << boost::current_exception_diagnostic_information()
                               << ", on connection: " << state->m_multicastConnection.first << ":"
                               << state->m_multicastConnection.second
                               << ", interface: " << state->m_interfaceAddress);
#endif
    }
}

void MulticastReceiver::CheckCallbacks()
{
    const bool hasStandardCheck   = static_cast<bool>(m_state->m_checkBytesLeftToRead);
    const bool hasStandardHandler = static_cast<bool>(m_state->m_messageReceivedHandler);
    const bool hasExtendedCheck   = static_cast<bool>(m_state->m_checkBytesLeftToReadEx);
    const bool hasExtendedHandler = static_cast<bool>(m_state->m_messageReceivedHandlerEx);
    const bool standardCallbacks  = hasStandardCheck || hasStandardHandler;
    const bool extendedCallbacks  = hasExtendedCheck || hasExtendedHandler;

    if (standardCallbacks && extendedCallbacks)
    {
        BOOST_THROW_EXCEPTION(std::invalid_argument("Standard and extended receive callbacks "
                                                    "cannot be mixed"));
    }

    if (standardCallbacks)
    {
        if (!hasStandardCheck || !hasStandardHandler)
        {
            BOOST_THROW_EXCEPTION(std::invalid_argument("Both standard receive callbacks "
                                                        "must be supplied"));
        }

        m_state->m_useExtendedCallbacks = false;
    }
    else if (extendedCallbacks)
    {
        if (!hasExtendedCheck || !hasExtendedHandler)
        {
            BOOST_THROW_EXCEPTION(std::invalid_argument("Both extended receive callbacks "
                                                        "must be supplied"));
        }

        m_state->m_useExtendedCallbacks = true;
    }
    else
    {
        BOOST_THROW_EXCEPTION(std::invalid_argument("A complete pair of receive callbacks "
                                                    "must be supplied"));
    }
}

} // namespace udp
} // namespace asio
} // namespace core_lib
