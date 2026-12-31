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
 * \file TcpConnection.cpp
 * \brief File containing TCP connection class definition.
 */

#include "Asio/TcpConnection.h"
#include "Asio/TcpConnections.h"
#include <algorithm>
#include <limits>
#include <cstring>
#include <ios>
#include <stdexcept>
#include <cassert>
#include <boost/bind.hpp>
#include <boost/exception/all.hpp>
#if defined(USE_SOCKET_DEBUG)
#include "DebugLog/DebugLogging.h"
#endif

namespace core_lib
{
namespace asio
{
namespace tcp
{

// ****************************************************************************
// 'class TcpConnection' definition
// ****************************************************************************
TcpConnection::AsyncSendState::AsyncSendState(size_t maxOutstanding, size_t poolMsgSize,
                                              size_t poolMsgCount)
    : m_maxOutstanding{maxOutstanding}
    , m_poolMsgSize{poolMsgSize}
{
    if (m_maxOutstanding == 0 || m_poolMsgSize == 0)
    {
        return;
    }

    const size_t slotCount =
        poolMsgCount == 0 ? m_maxOutstanding : std::min(poolMsgCount, m_maxOutstanding);

    m_msgPool.resize(slotCount);
    m_availablePoolIndices.reserve(slotCount);

    for (size_t i = 0; i < slotCount; ++i)
    {
        m_availablePoolIndices.push_back(i);
    }
}

bool TcpConnection::AsyncSendState::TryReserve()
{
    auto outstanding = m_numUnsentAsyncMessages.load(std::memory_order_relaxed);

    while (outstanding < m_maxOutstanding)
    {
        if (m_numUnsentAsyncMessages.compare_exchange_weak(
                outstanding, outstanding + 1, std::memory_order_acq_rel, std::memory_order_relaxed))
        {
            return true;
        }
    }

    return false;
}

void TcpConnection::AsyncSendState::ReleaseReservation() NO_EXCEPT_
{
    m_numUnsentAsyncMessages.fetch_sub(1, std::memory_order_acq_rel);
}

bool TcpConnection::AsyncSendState::TryAcquirePoolIndex(size_t& index)
{
    std::lock_guard<std::mutex> lock{m_poolMutex};

    if (m_availablePoolIndices.empty())
    {
        return false;
    }

    index = m_availablePoolIndices.back();

    m_availablePoolIndices.pop_back();

    return true;
}

void TcpConnection::AsyncSendState::ReleasePoolIndex(size_t index) NO_EXCEPT_
{
    std::lock_guard<std::mutex> lock{m_poolMutex};

    m_availablePoolIndices.push_back(index);
}

TcpConnection::PendingWrite::PendingWrite(PendingWrite&& other) NO_EXCEPT_
    : state{std::move(other.state)},
      kind{other.kind},
      len{other.len},
      poolIndex{other.poolIndex},
      dyn{std::move(other.dyn)}
{
    other.kind      = eKind::dynamic;
    other.len       = 0;
    other.poolIndex = 0;
}

TcpConnection::PendingWrite& TcpConnection::PendingWrite::operator=(PendingWrite&& other) NO_EXCEPT_
{
    if (this != &other)
    {
        // Release any resources already owned by this object.
        Reset();

        state     = std::move(other.state);
        kind      = other.kind;
        len       = other.len;
        poolIndex = other.poolIndex;
        dyn       = std::move(other.dyn);

        other.kind      = eKind::dynamic;
        other.len       = 0;
        other.poolIndex = 0;
    }

    return *this;
}

TcpConnection::PendingWrite::~PendingWrite()
{
    Reset();
}

void TcpConnection::PendingWrite::Reset() NO_EXCEPT_
{
    if (!state)
    {
        return;
    }

    if (kind == eKind::pool)
    {
        state->ReleasePoolIndex(poolIndex);
    }
    else
    {
        dyn.reset();
    }

    // Release backing storage before making the
    // outstanding-message slot available again.
    state->ReleaseReservation();

    state.reset();

    kind      = eKind::dynamic;
    len       = 0;
    poolIndex = 0;
}

const char* TcpConnection::PendingWrite::Data() const NO_EXCEPT_
{
    if (kind == eKind::pool)
    {
        return state->m_msgPool[poolIndex].data();
    }

    return dyn->data();
}

TcpConnection::TcpConnection(asio_compat::io_service_t&                 ioService,
                             const std::shared_ptr<TcpConnections>&     connections,
                             const defs::check_bytes_left_to_read_t&    checkBytesLeftToRead,
                             const defs::message_received_handler_t&    messageReceivedHandler,
                             const TcpConnSettings&                     settings,
                             const defs::message_received_handler_ex_t& messageReceivedHandlerEx,
                             const defs::check_bytes_left_to_read_ex_t& checkBytesLeftToReadEx)
    : m_ioService{ioService}
    , m_closing{false}
    , m_strand(asio_compat::make_strand(ioService))
    , m_connections{connections}
    , m_checkBytesLeftToRead{checkBytesLeftToRead}
    , m_checkBytesLeftToReadEx{checkBytesLeftToReadEx}
    , m_messageReceivedHandler{messageReceivedHandler}
    , m_messageReceivedHandlerEx{messageReceivedHandlerEx}
    , m_settings{settings}
    , m_socket{ioService}
{
    CheckCallbacks();

    InitialiseMsgPool();

#if defined(USE_SOCKET_DEBUG)
    DEBUG_MESSAGE_EX_DEBUG("Reserving memory for accumulated message buffer as: "
                           << ReceiveMessageReserveSize() << " bytes");
#endif

    m_messageBuffer.reserve(ReceiveMessageReserveSize());
}

// [DEPRECATED]
TcpConnection::TcpConnection(asio_compat::io_service_t&              ioService,
                             const std::shared_ptr<TcpConnections>&  connections,
                             size_t                                  minAmountToRead,
                             const defs::check_bytes_left_to_read_t& checkBytesLeftToRead,
                             const defs::message_received_handler_t& messageReceivedHandler,
                             eSendOption sendOption, size_t maxAllowedUnsentAsyncMessages,
                             size_t sendPoolMsgSize)
    : m_ioService{ioService}
    , m_closing{false}
    , m_strand{asio_compat::make_strand(ioService)}
    , m_connections{connections}
    , m_checkBytesLeftToRead{checkBytesLeftToRead}
    , m_messageReceivedHandler{messageReceivedHandler}
    , m_socket{ioService}
{
    CheckCallbacks();

    m_settings.minAmountToRead               = minAmountToRead;
    m_settings.sendOption                    = sendOption;
    m_settings.maxAllowedUnsentAsyncMessages = maxAllowedUnsentAsyncMessages;
    m_settings.sendPoolMsgSize               = sendPoolMsgSize;

    InitialiseMsgPool();

#if defined(USE_SOCKET_DEBUG)
    DEBUG_MESSAGE_EX_DEBUG("Reserving memory for accumulated message buffer as: "
                           << ReceiveMessageReserveSize() << " bytes");
#endif

    m_messageBuffer.reserve(ReceiveMessageReserveSize());
}

boost_tcp_t::socket& TcpConnection::Socket()
{
    return m_socket;
}

const boost_tcp_t::socket& TcpConnection::Socket() const
{
    return m_socket;
}

bool TcpConnection::Connect(const defs::connection_t& endPoint)
{
    struct ConnectAttempt
    {
        boost_sys::error_code error;
        SyncEvent             done{eNotifyType::signalOneThread,
                                   eResetCondition::manualReset,
                                   eIntialCondition::notSignalled};
    };

    // Connect waits for a handler on this I/O service.
    if (IsClosing() || m_ioService.stopped() || m_strand.running_in_this_thread()
#if BOOST_VERSION >= 106600
        || m_ioService.get_executor().running_in_this_thread()
#endif
    )
    {
        return false;
    }

    try
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_INFO("Connecting TCP socket endpoint to: " << endPoint.first << ":"
                                                                    << endPoint.second);
#endif

        const boost_tcp_t::endpoint tcpEndPoint(asio_compat::make_address(endPoint.first),
                                                endPoint.second);

        auto attempt = std::make_shared<ConnectAttempt>();
        auto self    = shared_from_this();

        m_socket.async_connect(tcpEndPoint,
                               asio_compat::wrap(m_strand,
                                                 [self, attempt](const boost_sys::error_code& ec)
                                                 {
                                                     // Keep the connection and attempt alive
                                                     // through completion.
                                                     (void)self;
                                                     attempt->error = ec;
                                                     attempt->done.Signal();
                                                 }));

        if (!attempt->done.WaitForTime(m_settings.maxTcpConnectTimeout))
        {
#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("Async connect timeout, for: " << endPoint.first << ":"
                                                                  << endPoint.second);
#endif
            boost_sys::error_code ec;
            m_socket.close(ec);
            return false;
        }

        if (attempt->error)
        {
#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("Async connect reported an error: "
                                   << attempt->error.message() << ", for: " << endPoint.first << ":"
                                   << endPoint.second);
#endif
            boost_sys::error_code ec;
            m_socket.close(ec);
            return false;
        }

        if (!ApplySocketOptions(endPoint))
        {
            boost_sys::error_code ec;
            m_socket.close(ec);
            return false;
        }

#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_INFO("Calling StartAsyncRead for first time after connection for: "
                              << endPoint.first << ":" << endPoint.second);
#endif

        StartAsyncRead(endPoint);
        return true;
    }
    catch (...)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Exception caught while connecting socket: "
                               << boost::current_exception_diagnostic_information()
                               << ", for: " << endPoint.first << ":" << endPoint.second);
#endif
        return false;
    }
}

void TcpConnection::CloseConnectionAsync()
{
    std::lock_guard<std::mutex> lock{m_closeMutex};

    if (IsClosing() || m_closePosted)
    {
        return;
    }

    auto self = shared_from_this();
    asio_compat::post(m_strand, [self] { self->ProcessCloseSocket(); });

    // Publish the request only after post succeeds. The posted close
    // takes this same mutex before executing the close transition.
    m_closePosted = true;
    m_closing.store(true, std::memory_order_release);
}

void TcpConnection::CloseConnection()
{
    // Keep the event and the connection alive for the whole wait.
    auto self = shared_from_this();

    if (m_closedEvent.WaitForTime(0))
    {
        return;
    }

    if (m_strand.running_in_this_thread()
#if BOOST_VERSION >= 106600
        || m_ioService.get_executor().running_in_this_thread()
#endif
    )
    {
        throw std::logic_error("Blocking TCP close called from an I/O handler");
    }

    CloseConnectionAsync();

    while (!m_closedEvent.WaitForTime(50))
    {
        if (m_ioService.stopped() && !m_closedEvent.WaitForTime(0))
        {
            throw std::runtime_error("I/O service stopped before TCP close completed");
        }
    }
}

void TcpConnection::ProcessCloseSocket()
{
    if (m_closeStarted)
    {
        return;
    }

    m_closeStarted = true;
    {
        std::lock_guard<std::mutex> lock{m_closeMutex};
        m_closing.store(true, std::memory_order_release);
    }

    DiscardQueuedWritesOnStrand();

    boost_sys::error_code ec;
    m_socket.shutdown(boost_tcp_t::socket::shutdown_both, ec);
    m_socket.close(ec);

    try
    {
        DestroySelfOnStrand();
    }
    catch (...)
    {
        // Report through the existing diagnostic facility if it is
        // safe to call here. Keep the exception out of io_service::run().
    }

    m_closedEvent.Signal();
}

void TcpConnection::DestroySelf()
{
    if (m_strand.running_in_this_thread())
    {
        ProcessCloseSocket();
    }
    else
    {
        CloseConnectionAsync();
    }
}

void TcpConnection::AbortReceiveOnStrand()
{
    ProcessCloseSocket();
}

bool TcpConnection::ApplySocketOptions(HGL_ARG_MAYBE_UNUSED defs::connection_t const& endPoint)
{
    CORELIB_UNUSED_ARG(endPoint)

    try
    {
        bool                  nagleOff = m_settings.sendOption == eSendOption::nagleOff;
        boost_tcp_t::no_delay nagleOption(nagleOff);
        m_socket.set_option(nagleOption);

#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_INFO("Setting socket option for: " << endPoint.first << ":"
                                                            << endPoint.second << ", nagle off: "
                                                            << std::boolalpha << nagleOff);
#endif

        bool keepAliveOn = m_settings.keepAliveOption == eKeepAliveOption::on;
        boost::asio::socket_base::keep_alive option(keepAliveOn);
        m_socket.set_option(option);

#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_INFO("Setting socket option for: "
                              << endPoint.first << ":" << endPoint.second
                              << ", keep-alive on: " << std::boolalpha << keepAliveOn);
#endif

        if (m_settings.recvBufferSize > 0)
        {
            boost::asio::socket_base::receive_buffer_size recvBufOption(
                static_cast<int>(m_settings.recvBufferSize));
            m_socket.set_option(recvBufOption);

#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("Setting socket option for: "
                                   << endPoint.first << ":" << endPoint.second
                                   << ", recv buf size: " << m_settings.recvBufferSize);
#endif
        }

        if (m_settings.sendBufferSize > 0)
        {
            boost::asio::socket_base::send_buffer_size sendBufOption(
                static_cast<int>(m_settings.sendBufferSize));
            m_socket.set_option(sendBufOption);

#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("Setting socket option for: "
                                   << endPoint.first << ":" << endPoint.second
                                   << ", send buf size: " << m_settings.sendBufferSize);
#endif
        }
    }
    catch (...)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Exception caught while setting socket options for: "
                               << endPoint.first << ":" << endPoint.second
                               << ", error: " << boost::current_exception_diagnostic_information());
#endif
        return false;
    }

    return true;
}

bool TcpConnection::IsClosing() const
{
    return m_closing.load(std::memory_order_acquire);
}

void TcpConnection::DestroySelfOnStrand()
{
    // Lock weak_ptr safely
    auto connections = m_connections.lock();

    if (!connections)
    {
        return;
    }

    connections->Remove(shared_from_this());
}

void TcpConnection::StartAsyncRead(const defs::connection_t& endPoint)
{
    std::unique_lock<std::mutex> closeLock{m_closeMutex};

    if (IsClosing())
    {
        return;
    }

    // Reduce scope of mutex to store endpoint
    {
        std::lock_guard<std::mutex> lock{m_mutex};
        m_endPoint = endPoint;
    }

    auto self = shared_from_this();

    auto connections = self->m_connections.lock();

    if (!connections)
    {
        // Server already destroyed → nothing to remove
        return;
    }

    connections->Add(self->m_endPoint, self);

    try
    {
        asio_compat::post(m_strand,
                          boost::bind(&TcpConnection::AsyncReadFromSocket,
                                      self,
                                      self->m_settings.minAmountToRead));
    }
    catch (...)
    {
        closeLock.unlock();
        DestroySelf();
        throw;
    }
}

void TcpConnection::AsyncReadFromSocket(size_t amountToRead)
{
    if (IsClosing())
    {
        return;
    }

    if (amountToRead == 0 || !IsReceiveSizeValid(amountToRead))
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Invalid receive size for: "
                               << m_endPoint.first << ":" << m_endPoint.second
                               << ", requested bytes: " << amountToRead
                               << ", current message size: " << m_messageSize);
#endif

        AbortReceiveOnStrand();
        return;
    }

    const auto requiredSize = m_messageSize + amountToRead;

    try
    {
        // Grow the writable storage only when necessary.
        // Existing elements are reused without zero-initialisation.
        if (requiredSize > m_messageBuffer.size())
        {
            m_messageBuffer.resize(requiredSize);
        }

        boost_asio::async_read(
            m_socket,
            boost_asio::buffer(m_messageBuffer.data() + m_messageSize, amountToRead),
            asio_compat::wrap(m_strand,
                              boost::bind(&TcpConnection::ReadComplete,
                                          shared_from_this(),
                                          boost_placeholders::error,
                                          boost_placeholders::bytes_transferred,
                                          amountToRead)));
    }
    catch (...)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Failed to initiate asynchronous read, for: "
                               << m_endPoint.first << ":" << m_endPoint.second);
#endif

        AbortReceiveOnStrand();
    }
}

void TcpConnection::ReadComplete(const boost_sys::error_code& error, size_t bytesReceived,
                                 size_t bytesExpected)
{
    if (IsClosing())
    {
        return;
    }

    size_t numBytes    = 0;
    bool   clearMsgBuf = false;

    if (error)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Error in ReadComplete, error: "
                               << error.message() << ", " << error.category().name() << ", "
                               << error.value() << ", will safely self-destruct, for: "
                               << m_endPoint.first << ":" << m_endPoint.second);
#endif

        DestroySelf();
        return;
    }

    if (bytesReceived != bytesExpected)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_WARNING("Warning in ReadComplete, "
                                 "bytesReceived != bytesExpected, will "
                                 "reset read buffers and try to read again, for: "
                                 << m_endPoint.first << ":" << m_endPoint.second);
#endif

        numBytes    = m_settings.minAmountToRead;
        clearMsgBuf = true;
    }
    else
    {
        // The requested bytes have been successfully received.
        // Extend the logical message size.
        m_messageSize += bytesReceived;

        try
        {
            if (m_useExtendedCallbacks)
            {
                numBytes = ProcessMessageEx(clearMsgBuf);
            }
            else
            {
                numBytes = ProcessMessage(clearMsgBuf);
            }
        }
        catch (...)
        {
#if defined(USE_SOCKET_DEBUG)
            DEBUG_MESSAGE_EX_ERROR("Error in ReadComplete, error: "
                                   << boost::current_exception_diagnostic_information()
                                   << ", for: " << m_endPoint.first << ":" << m_endPoint.second);
#endif

            numBytes    = m_settings.minAmountToRead;
            clearMsgBuf = true;
        }
    }

    if (clearMsgBuf)
    {
        // Reset the logical message size without clearing
        // the underlying writable storage.
        m_messageSize = 0;

        const auto reserveSize = ReceiveMessageReserveSize();

        if (m_messageBuffer.capacity() > reserveSize)
        {
            try
            {
                defs::char_buffer_t tmp;
                tmp.reserve(reserveSize);
                m_messageBuffer.swap(tmp);
            }
            catch (...)
            {
                // Reclaiming excess capacity is an optimisation.
                // If allocation fails, retain the existing buffer.
            }
        }
    }

    if (numBytes > 0)
    {
        if (!IsClosing())
        {
            asio_compat::dispatch(
                m_strand,
                boost::bind(&TcpConnection::AsyncReadFromSocket, shared_from_this(), numBytes));
        }
    }
}

bool TcpConnection::SendMessageAsync(defs::char_buf_cspan_t message)
{
    if (IsClosing())
    {
        return false;
    }

    PendingWrite w;

    if (!AcquirePendingWrite(message, w))
    {
        return false;
    }

    return PostPreparedWrite(std::move(w));
}

TcpConnection::SendBuffer TcpConnection::AcquireAsyncSendBuffer(size_t wireBytes)
{
    SendBuffer  buffer;
    const auto& state = m_asyncSendState;

    if (IsClosing() || !state || wireBytes == 0 || state->m_msgPool.empty() ||
        wireBytes > state->m_poolMsgSize)
    {
        return buffer;
    }

    if (!state->TryReserve())
    {
        state->m_outstandingLimitRejects.fetch_add(1, std::memory_order_relaxed);
        return buffer;
    }

    // Own the reservation before acquiring or allocating a slot.
    auto& write = buffer.m_write;
    write.state = state;

    try
    {
        size_t index = 0;
        if (!state->TryAcquirePoolIndex(index))
        {
            return {};
        }

        write.kind      = PendingWrite::eKind::pool;
        write.poolIndex = index;

        auto& block = state->m_msgPool[index];
        if (block.size() < state->m_poolMsgSize)
        {
            block.resize(state->m_poolMsgSize);
        }

        write.len = wireBytes;

        if (IsClosing())
        {
            return {};
        }
    }
    catch (...)
    {
        return {};
    }

    return buffer;
}

bool TcpConnection::SendMessageAsync(SendBuffer buffer)
{
    if (!buffer || IsClosing() || buffer.m_write.state != m_asyncSendState)
    {
        return false;
    }

    return PostPreparedWrite(std::move(buffer.m_write));
}

bool TcpConnection::SendMessageSync(defs::char_buf_cspan_t message)
{
    if (IsClosing())
    {
        return false;
    }

    size_t bytesSent;

    try
    {
        bytesSent = boost_asio::write(m_socket, boost_asio::buffer(message.data(), message.size()));
    }
    catch (...)
    {
        bytesSent = 0;
    }

    bool success = (bytesSent == message.size());

    if (!success)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Error in SendMessageSync, bytesSent != message.size(), will safely "
                               "self-destruct, for: "
                               << m_endPoint.first << ":" << m_endPoint.second);
#endif
        DestroySelf();
    }

    return success;
}

// -----------------------------------------------------------------------------
// High-performance async write pipeline (strand-only)
// -----------------------------------------------------------------------------

void TcpConnection::EnqueuePreparedSendOnStrand(PendingWrite w)
{
    if (IsClosing())
    {
        // RAII automatically releases the prepared write.
        return;
    }

    try
    {
        m_pendingWrites.push_back(std::move(w));
    }
    catch (...)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Failed to enqueue asynchronous write, error: "
                               << boost::current_exception_diagnostic_information()
                               << ", for: " << m_endPoint.first << ":" << m_endPoint.second);
#endif

        // Release the prepared write before terminating
        // the connection.
        w.Reset();

        AbortAsyncWriteOnStrand();

        return;
    }

    StartNextWriteOnStrand();
}

void TcpConnection::StartNextWriteOnStrand()
{
    if (IsClosing())
    {
        DiscardQueuedWritesOnStrand();
        return;
    }

    if (m_writeInProgress || m_pendingWrites.empty())
    {
        return;
    }

    m_writeInProgress = true;

    try
    {
        DoAsyncWriteOnStrand(m_pendingWrites.front());
    }
    catch (...)
    {
        // Initiation failed before an asynchronous
        // operation was successfully established.
        m_writeInProgress = false;

#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Failed to initiate asynchronous write, error: "
                               << boost::current_exception_diagnostic_information()
                               << ", for: " << m_endPoint.first << ":" << m_endPoint.second);
#endif

        AbortAsyncWriteOnStrand();
    }
}

void TcpConnection::DoAsyncWriteOnStrand(const PendingWrite& w)
{
    boost_asio::async_write(
        m_socket,
        boost_asio::buffer(w.Data(), w.len),
        asio_compat::wrap(
            m_strand,
            boost::bind(&TcpConnection::WriteCompleteOnStrand, shared_from_this(), _1, _2)));
}

void TcpConnection::WriteCompleteOnStrand(const boost_sys::error_code& error,
                                          size_t                       bytesTransferred)
{
    // An outstanding write must own the front entry.
    assert(m_writeInProgress);
    assert(!m_pendingWrites.empty());

    if (!m_writeInProgress || m_pendingWrites.empty())
    {
        m_writeInProgress = false;

        AbortAsyncWriteOnStrand();

        return;
    }

    const auto bytesExpected = m_pendingWrites.front().len;

    // Asio has completed its access to this buffer.
    // RAII releases the buffer and its reservation.
    m_pendingWrites.pop_front();

    m_writeInProgress = false;

    // A shutdown may have been requested while the
    // asynchronous write was outstanding.
    if (IsClosing())
    {
        DiscardQueuedWritesOnStrand();
        return;
    }

    if (error || bytesTransferred != bytesExpected)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Asynchronous write failed, error: "
                               << error.message() << ", " << error.category().name() << ", "
                               << error.value() << ", bytes transferred: " << bytesTransferred
                               << ", bytes expected: " << bytesExpected
                               << ", for: " << m_endPoint.first << ":" << m_endPoint.second);
#endif

        AbortAsyncWriteOnStrand();

        return;
    }

    StartNextWriteOnStrand();
}

void TcpConnection::DiscardQueuedWritesOnStrand() NO_EXCEPT_
{
    if (m_writeInProgress)
    {
        assert(!m_pendingWrites.empty());

        // The front entry owns the buffer currently
        // being accessed by Boost.Asio.
        //
        // Retain it until WriteCompleteOnStrand().
        while (m_pendingWrites.size() > 1)
        {
            m_pendingWrites.pop_back();
        }
    }
    else
    {
        // No outstanding socket write accesses
        // any of these buffers.
        m_pendingWrites.clear();
    }
}

void TcpConnection::AbortAsyncWriteOnStrand()
{
    ProcessCloseSocket();
}

size_t TcpConnection::NumberOfUnsentAsyncMessages() const
{
    if (!m_asyncSendState)
    {
        return 0;
    }

    return m_asyncSendState->m_numUnsentAsyncMessages.load(std::memory_order_acquire);
}

AsyncSendStats TcpConnection::GetAsyncSendStats() const
{
    AsyncSendStats stats;
    const auto&    state = m_asyncSendState;

    if (state)
    {
        stats.poolFallbacks        = state->m_poolFallbacks.load(std::memory_order_relaxed);
        stats.oversizedAllocations = state->m_oversizedAllocations.load(std::memory_order_relaxed);
        stats.outstandingLimitRejects =
            state->m_outstandingLimitRejects.load(std::memory_order_relaxed);
    }

    return stats;
}

void TcpConnection::InitialiseMsgPool()
{
    if (m_settings.maxAllowedUnsentAsyncMessages == 0)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_DEBUG("Async sending disabled because maximum "
                               "allowed unsent async messages is 0, for: "
                               << m_endPoint.first << ":" << m_endPoint.second);
#endif

        m_asyncSendState.reset();

        return;
    }

#if defined(USE_SOCKET_DEBUG)
    DEBUG_MESSAGE_EX_DEBUG("Initialising asynchronous send state with "
                           "maxAllowedUnsentAsyncMessages = "
                           << m_settings.maxAllowedUnsentAsyncMessages
                           << " and sendPoolMsgSize = " << m_settings.sendPoolMsgSize
                           << ", for: " << m_endPoint.first << ":" << m_endPoint.second);
#endif

    m_asyncSendState = std::make_shared<AsyncSendState>(m_settings.maxAllowedUnsentAsyncMessages,
                                                        m_settings.sendPoolMsgSize,
                                                        m_settings.sendPoolMsgCount);
}

bool TcpConnection::AcquirePendingWrite(defs::char_buf_cspan_t message, PendingWrite& w)
{
    // The caller supplies an empty PendingWrite.
    const auto& state = m_asyncSendState;

    if (!state)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_DEBUG("Cannot send async message because async "
                               "sending is disabled, for: "
                               << m_endPoint.first << ":" << m_endPoint.second);
#endif

        return false;
    }

    if (!state->TryReserve())
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_WARNING("Cannot send async message, currently at unsent "
                                 "async message count limit, for: "
                                 << m_endPoint.first << ":" << m_endPoint.second);
#endif
        state->m_outstandingLimitRejects.fetch_add(1, std::memory_order_relaxed);

        return false;
    }

    // Immediately transfer ownership of the reservation.
    // Copying this shared_ptr cannot allocate or throw.
    w.state = state;

    w.kind = PendingWrite::eKind::dynamic;
    w.len  = message.size();

    try
    {
        // Prefer pooled storage when enabled and the
        // message fits within a pool buffer.
        if (!state->m_msgPool.empty() && message.size() <= state->m_poolMsgSize)
        {
            size_t index = 0;

            if (state->TryAcquirePoolIndex(index))
            {
                // Immediately record ownership of the pool slot.
                w.kind      = PendingWrite::eKind::pool;
                w.poolIndex = index;

                auto& block = state->m_msgPool[index];

                // Allocate the backing buffer on first use and retain it for reuse.
                if (block.size() < state->m_poolMsgSize)
                {
                    block.resize(state->m_poolMsgSize);
                }

                if (!message.empty())
                {
                    std::memcpy(block.data(), message.data(), message.size());
                }

                return true;
            }
        }

        // Dynamic fallback when pooling is disabled,
        // the message is oversized, or the pool is exhausted.
        w.dyn = std::make_shared<defs::char_buffer_t>(message.begin(), message.end());

        if (!state->m_msgPool.empty())
        {
            if (message.size() <= state->m_poolMsgSize)
            {
                state->m_poolFallbacks.fetch_add(1, std::memory_order_relaxed);
            }
            else
            {
                state->m_oversizedAllocations.fetch_add(1, std::memory_order_relaxed);
            }
        }

        return true;
    }
    catch (...)
    {
        // RAII releases whichever resources were acquired.
        w.Reset();

#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Error preparing async send buffer, error: "
                               << boost::current_exception_diagnostic_information()
                               << ", for: " << m_endPoint.first << ":" << m_endPoint.second);
#endif

        return false;
    }
}

size_t TcpConnection::ReceiveMessageReserveSize() const
{
    const auto reserveSize = m_settings.recvMessageReserveSize;
    const auto maxSize     = m_settings.maxMessageSize;

    return maxSize == 0 ? reserveSize : std::min(reserveSize, maxSize);
}

bool TcpConnection::IsReceiveSizeValid(size_t amountToRead) const
{
    const auto currentSize = m_messageSize;
    const auto maxSize     = m_settings.maxMessageSize;

    if (amountToRead > m_messageBuffer.max_size() - currentSize)
    {
        return false;
    }

    if (maxSize != 0)
    {
        if (currentSize > maxSize)
        {
            return false;
        }

        if (amountToRead > maxSize - currentSize)
        {
            return false;
        }
    }

    return true;
}

void TcpConnection::CheckCallbacks()
{
    const bool hasStandardCheck   = static_cast<bool>(m_checkBytesLeftToRead);
    const bool hasStandardHandler = static_cast<bool>(m_messageReceivedHandler);
    const bool hasExtendedCheck   = static_cast<bool>(m_checkBytesLeftToReadEx);
    const bool hasExtendedHandler = static_cast<bool>(m_messageReceivedHandlerEx);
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

        m_useExtendedCallbacks = false;
    }
    else if (extendedCallbacks)
    {
        if (!hasExtendedCheck || !hasExtendedHandler)
        {
            BOOST_THROW_EXCEPTION(std::invalid_argument("Both extended receive callbacks "
                                                        "must be supplied"));
        }

        m_useExtendedCallbacks = true;
    }
    else
    {
        BOOST_THROW_EXCEPTION(std::invalid_argument("A complete pair of receive callbacks "
                                                    "must be supplied"));
    }
}

size_t TcpConnection::ProcessMessageResult(size_t numBytes, bool& clearMsgBuf)
{
    if (numBytes == 0 || numBytes == std::numeric_limits<size_t>::max())
    {
        // Complete message or invalid message/framing error.
        clearMsgBuf = true;

        return m_settings.minAmountToRead;
    }

    // Validate the complete remaining message size before
    // applying the maximum individual read chunk size.
    if (!IsReceiveSizeValid(numBytes))
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Received message exceeds permitted size, for: "
                               << m_endPoint.first << ":" << m_endPoint.second
                               << ", current message size: " << m_messageSize
                               << ", remaining bytes: " << numBytes
                               << ", maximum message size: " << m_settings.maxMessageSize);
#endif

        AbortReceiveOnStrand();

        return 0;
    }

    if (m_settings.maxReadChunkSize != 0)
    {
        numBytes = std::min(numBytes, m_settings.maxReadChunkSize);
    }

    return numBytes;
}

size_t TcpConnection::ProcessMessage(bool& clearMsgBuf)
{
    const auto message  = ReceivedMessage();
    const auto numBytes = m_checkBytesLeftToRead(message);

    if (numBytes == 0 && !IsClosing())
    {
        m_messageReceivedHandler(message);
    }

    return ProcessMessageResult(numBytes, clearMsgBuf);
}

size_t TcpConnection::ProcessMessageEx(bool& clearMsgBuf)
{
    const auto message  = ReceivedMessage();
    const auto numBytes = m_checkBytesLeftToReadEx(message, m_endPoint.first, m_endPoint.second);

    if (numBytes == 0 && !IsClosing())
    {
        m_messageReceivedHandlerEx(message, m_endPoint.first, m_endPoint.second);
    }

    return ProcessMessageResult(numBytes, clearMsgBuf);
}

defs::char_buf_cspan_t TcpConnection::ReceivedMessage() const
{
    return defs::char_buf_cspan_t{m_messageBuffer.data(), m_messageSize};
}

bool TcpConnection::PostPreparedWrite(PendingWrite&& write)
{
    try
    {
#if BOOST_VERSION >= 106600
        asio_compat::post(m_strand,
                          EnqueuePreparedSendHandler(shared_from_this(), std::move(write)));
#else
        auto handler =
            std::make_shared<EnqueuePreparedSendHandler>(shared_from_this(), std::move(write));

        asio_compat::post(m_strand, [handler]() { (*handler)(); });
#endif
        return true;
    }
    catch (...)
    {
#if defined(HGL_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Error posting asynchronous TCP send: "
                               << boost::current_exception_diagnostic_information());
#endif
        return false;
    }
}

} // namespace tcp
} // namespace asio
} // namespace core_lib
