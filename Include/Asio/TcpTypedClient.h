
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
 * \file TcpTypedClient.h
 * \brief File containing TCP typed client class declaration.
 */

#ifndef TCPTYPEDCLIENT
#define TCPTYPEDCLIENT

#include <mutex>
#include "TcpClient.h"
#include "MessageUtils.h"

/*! \brief The core_lib namespace. */
namespace core_lib
{
/*! \brief The asio namespace. */
namespace asio
{
/*! \brief The tcp namespace. */
namespace tcp
{

/*!
 * \brief A generic bi-directional TCP client.
 *
 * The template argument defines a message builder object that
 * must have an interface compatible with that of the class
 * asio::messages::MessageBuilder.
 *
 * This class forms the underpinnings of the SimpleTcpClient class.
 *
 * This is also the class to be used when the user wants to specify their own message builder type
 * and message header type.
 */
template <typename MsgBldr> class TcpTypedClient final
{
public:
    /*! \brief Default constructor - deleted. */
    TcpTypedClient() = delete;
    /*! \brief Copy constructor - deleted. */
    TcpTypedClient(const TcpTypedClient&) = delete;
    /*! \brief Copy assignment operator - deleted. */
    TcpTypedClient& operator=(const TcpTypedClient&) = delete;
    /*! \brief Move constructor - deleted. */
    TcpTypedClient(TcpTypedClient&&) = delete;
    /*! \brief Move assignment operator - deleted. */
    TcpTypedClient& operator=(TcpTypedClient&&) = delete;
    /*!
     * \brief Initialisation constructor.
     * \param[in] ioService - External boost IO service to manage ASIO.
     * \param[in] server - Connection object describing target server's address and port.
     * \param[in] checkBytesLeftToRead - Function object capable of decoding the message and
     *            computing how many bytes are left until a complete message.
     * \param[in] messageReceivedHandler - Function object capable of handling a received message
     * and dispatching it accordingly.
     * \param[in] messageBuilder - A const reference to our
     * persistent message builder object of type MsgBldr.
     * \param[in] settings - structure containing
     * connection options and behavioural settings.
     * \param[in] messageReceivedHandlerEx - Special
     * callback for when socket is used for special use cases where the message handler needs the
     * endpoint details passed to it. If this is defined then you ideally would set
     * messageReceivedHandler = {}.
     * \param[in] checkBytesLeftToReadEx - Function object capable of decoding the message and
     * computing how many bytes are left until a complete message. Extended to take endpoint
     * details.
     *
     * Typically use this constructor when managing a bool of threads using an instance of
     * IoContextThreadGroup in your application to manage a pool of std::threads.
     * This means you can use a single thread pool and all ASIO operations will be executed
     * using this thread pool managed by a single IO service. This is the recommended constructor.
     */
    TcpTypedClient(asio_compat::io_service_t& ioService,
	            const defs::connection_t& server,
                const defs::check_bytes_left_to_read_t& checkBytesLeftToRead,
                const defs::message_received_handler_t& messageReceivedHandler,
                const MsgBldr& messageBuilder,
				TcpConnSettings const& settings = {},
                defs::message_received_handler_ex_t const& messageReceivedHandlerEx = {},
                defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx   = {})
        : m_messageBuilder{messageBuilder}
        , m_tcpClient{ioService,
                      server,
                      checkBytesLeftToRead,
                      messageReceivedHandler,
                      settings,
                      messageReceivedHandlerEx,
                      checkBytesLeftToReadEx}
    {
    }
    /*!
     * \brief Initialisation constructor.
     * \param[in] server - Connection object describing target server's address and port.
     * \param[in] checkBytesLeftToRead - Function object capable of decoding the message and
     *            computing how many bytes are left until a complete message.
     * \param[in] messageReceivedHandler - Function object capable of handling a received message
     * and dispatching it accordingly.
     * \param[in] messageBuilder - A const reference to our
     * persistent message builder object of type MsgBldr.
     * \param[in] settings - structure containing
     * connection options and behavioural settings.
     * \param[in] messageReceivedHandlerEx - Special
     * callback for when socket is used for special use cases where the message handler needs the
     * endpoint details passed to it. If this is defined then you ideally would set
     * messageReceivedHandler = {}.
     * \param[in] checkBytesLeftToReadEx - Function object capable of decoding the message and
     * computing how many bytes are left until a complete message. Extended to take endpoint
     * details.
     *
     * This constructor does not require an external IO service to run instead it creates
     * its own IO service object along with its own thread. For very simple cases this
     * version will be fine but in more performance and resource critical situations the
     * external IO service constructor is recommended.
     */
    TcpTypedClient(const defs::connection_t& server,
                const defs::check_bytes_left_to_read_t& checkBytesLeftToRead,
                const defs::message_received_handler_t& messageReceivedHandler,
                const MsgBldr& messageBuilder,
				TcpConnSettings const& settings = {},
                defs::message_received_handler_ex_t const& messageReceivedHandlerEx = {},
                defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx   = {})
        : m_messageBuilder{messageBuilder}
        , m_tcpClient{server,
                      checkBytesLeftToRead,
                      messageReceivedHandler,
                      settings,
                      messageReceivedHandlerEx,
                      checkBytesLeftToReadEx}
    {
    }
    /*! \brief Default destructor. */
    ~TcpTypedClient() = default;
    /*!
     * \brief Retrieve server connection details.
     * \return - Connection object describing target server's address and port.
     */
    defs::connection_t ServerConnection() const
    {
        return m_tcpClient.ServerConnection();
    }
    /*!
     * \brief Check if the client is connected to the server.
     * \return True if connected, false otherwise.
     */
    bool Connected() const
    {
        return m_tcpClient.Connected();
    }
    /*!
     * \brief Retrieve this client's connection details
     * \return Connection object describing this client's address and port.
     *
     * Throws xUnknownConnectionError is remoteEnd is not valid.
     */
    defs::connection_t GetClientDetailsForServer()
    {
        m_tcpClient.CheckAndCreateConnection();
        return m_tcpClient.GetClientDetailsForServer();
    }
    /*! \brief Manually close the connection.
     *
     * Note that this object uses RAII so will close the connection when destroyed.
     */
    void CloseConnection()
    {
        m_tcpClient.CloseConnection();
    }
    /*!
     * \brief Reconnect the socket to a particular server target connection.
     * \param[in] server - Connection object describing target server's address and port.
     * \param[in] settings - structure containing connection options and behavioural settings.
     */
    void Reconnect(defs::connection_t const& server, TcpConnSettings const& settings = {})
    {
        m_tcpClient.Reconnect(server, settings);
    }
    /*!
     * \brief Send a header-only message to the server asynchronously.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the server should send the
     * response, the default value will mean the response address will point to this client socket.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately.
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     * This method gives best performance when sending. Furthermore this method
     * only sends a simple core_lib::asio::HGL_MSG_HDR object to
     * the server.
     */
    bool SendMessageToServerAsync(int32_t messageId,
                             const defs::connection_t& responseAddress = defs::NULL_CONNECTION)
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto const& messageBuffer = messages::BuildMessage(
                messageId, responseAddress, GetClientDetailsForServer(), m_messageBuilder);
            return m_tcpClient.SendMessageToServerAsync(messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a header-only message to the server synchronously.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the server should send the
     * response, the default value will mean the response address will point to this client socket.
     * \return Returns the success state of the send as a boolean.
     */
    bool SendMessageToServerSync(int32_t messageId,
                            const defs::connection_t& responseAddress = defs::NULL_CONNECTION)
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer = messages::BuildMessage(
                messageId, responseAddress, GetClientDetailsForServer(), m_messageBuilder);
            return m_tcpClient.SendMessageToServerSync(messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a header plus message buffer to the server asynchronously.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] message - Message buffer.
     * \param[in] responseAddress - (Optional) The address and port where the server should send the
     * response, the default value will mean the response address will point to this client socket.
     * \param[in] archiveType - Archive type used to when creating the messageBuffer. Depends on how
     * message buffer has been serialised.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately.
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     * This method gives best performance when sending. Furthermore this method
     * only sends a simple core_lib::asio::HGL_MSG_HDR object to
     * the server.
     */
    bool SendMessageToServerAsync(int32_t messageId,
                            defs::char_buf_cspan_t message,
                            const defs::connection_t& responseAddress = defs::NULL_CONNECTION,
                            defs::eArchiveType        archiveType = defs::eArchiveType::raw)
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer = messages::BuildMessage(
                message, messageId, responseAddress, GetClientDetailsForServer(), m_messageBuilder, archiveType);
            return m_tcpClient.SendMessageToServerAsync(messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }

    /*!
     * \brief Send a header plus message buffer to the server synchronously.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] message - Message buffer.
     * \param[in] responseAddress - (Optional) The address and port where the server should send the
     * response, the default value will mean the response address will point to this client socket.
     * \param[in] archiveType - Archive type used to when creating the messageBuffer. Depends on how
     * message buffer has been serialised.
     * \return Returns the success state of the send as a boolean.
     */
    bool SendMessageToServerSync(int32_t messageId,
                            defs::char_buf_cspan_t message,
                            const defs::connection_t& responseAddress = defs::NULL_CONNECTION,
                            defs::eArchiveType        archiveType = defs::eArchiveType::raw)
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto  messageBuffer = messages::BuildMessage(
                message, messageId, responseAddress, GetClientDetailsForServer(), m_messageBuilder, archiveType);
            return m_tcpClient.SendMessageToServerSync(messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a full message to the server asynchronously.
     * \param[in] message - The message of type T to send behind the header serialized to an
     * boost::serialization-compatible archive of type A.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the server should send the
     * response, the default value will mean the response address will point to this client socket.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     * This method gives best performance when sending.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool SendMessageToServerAsync(const T& message,
	                        int32_t messageId,
                            const defs::connection_t& responseAddress = defs::NULL_CONNECTION)
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer = messages::BuildMessage<T, A, MsgBldr>(
                message, messageId, responseAddress, GetClientDetailsForServer(), m_messageBuilder);
            return m_tcpClient.SendMessageToServerAsync(messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a full message to the server synchronously.
     * \param[in] message - The message of type T to send behind the header serialized to an
     * boost::serialization-compatible archive of type A.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the server should send the
     * response, the default value will mean the response address will point to this client socket.
     * \return Returns the success state of the send as a boolean.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool SendMessageToServerSync(const T& message,
	                        int32_t messageId,
                            const defs::connection_t& responseAddress = defs::NULL_CONNECTION)
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer = messages::BuildMessage<T, A, MsgBldr>(
                message, messageId, responseAddress, GetClientDetailsForServer(), m_messageBuilder);
            return m_tcpClient.SendMessageToServerSync(messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }

    /*!
     * \brief Build an message from a raw payload in a leased TCP send buffer
     *        and post it for asynchronous transmission.
     * \param[in] message Non-empty payload to copy after the HGL header.
     * \param[in] messageId Command ID to write into the header.
     * \param[in] responseAddress Address and port for replies. If set to
     *           defs::NULL_CONNECTION, uses the local TCP endpoint.
     * \return True if the message was posted for asynchronous sending. False if
     *         the payload is invalid, a pool lease cannot be acquired, or building
     *         or posting the message fails.
     * \note Pooling must be enabled and the complete frame must fit in one slot.
     *       A successful return indicates that the frame was queued for sending.
     */
    bool SendMessageToServerPooledAsync(
        defs::char_buf_cspan_t message, int32_t messageId,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION)
    {
        const size_t headerBytes  = sizeof(HGL_MSG_HDR);
        const size_t maxWireBytes = (std::numeric_limits<uint32_t>::max)();

        if (message.empty() || message.size() > maxWireBytes - headerBytes)
        {
            return false;
        }

        std::lock_guard<std::mutex> lock{m_sendMutex};

        try
        {
            auto buffer = m_tcpClient.AcquireAsyncSendBuffer(headerBytes + message.size());

            if (!buffer)
            {
                return false;
            }

            // Acquisition has already connected if needed.
            const auto fallbackResponseAddress = (responseAddress == defs::NULL_CONNECTION)
                                                     ? m_tcpClient.GetClientDetailsForServer()
                                                     : defs::NULL_CONNECTION;

            const defs::char_buf_span_t destination{buffer.Data(), buffer.Size()};

            if (!messages::BuildMessageInto(destination,
                                            message,
                                            messageId,
                                            responseAddress,
                                            fallbackResponseAddress,
                                            m_messageBuilder))
            {
                return false;
            }

            return m_tcpClient.SendMessageToServerAsync(std::move(buffer));
        }
        catch (...)
        {
            return false;
        }
    }

    /*!
     * \brief Serialise an object, build its message in a leased TCP send
     *        buffer, and post it for asynchronous transmission.
     *
     * The object is first serialised into the builder's scratch buffer. Once
     * the wire length is known, the builder writes the header and copies the
     * serialised payload directly into the leased buffer.
     *
     * \tparam T Type of the object to serialise.
     * \tparam A Output archive type. Defaults to serialize::archives::out_port_bin_t.
     * \param[in] messageId Command ID to write into the header.
     * \param[in] message Object to serialise.
     * \param[in] responseAddress Address and port for replies. If set to
     *           defs::NULL_CONNECTION, uses the local TCP endpoint.
     * \return True if the message was posted for asynchronous sending. False if
     *         serialisation fails, a pool lease cannot be acquired, or building
     *         or posting the message fails.
     * \note Pooling must be enabled and the complete frame must fit in one slot.
     *       A successful return indicates that the frame was queued for sending.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool SendMessageToServerPooledAsync(
        int32_t messageId, const T& message,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION)
    {
        std::lock_guard<std::mutex> lock{m_sendMutex};

        try
        {
            // Use the typed accessor here so the fallback can connect on demand
            // before the builder starts framing the message.
            const auto fallbackResponseAddress = (responseAddress == defs::NULL_CONNECTION)
                                                     ? GetClientDetailsForServer()
                                                     : defs::NULL_CONNECTION;

            TcpConnection::SendBuffer buffer;

            const bool built = messages::BuildMessageInto<T, A>(
                messageId,
                message,
                responseAddress,
                fallbackResponseAddress,
                m_messageBuilder,
                [&](size_t wireBytes) -> defs::char_buf_span_t
                {
                    buffer = m_tcpClient.AcquireAsyncSendBuffer(wireBytes);

                    if (!buffer)
                    {
                        return {};
                    }

                    return defs::char_buf_span_t(buffer.Data(), buffer.Size());
                });

            if (!built)
            {
                return false;
            }

            return m_tcpClient.SendMessageToServerAsync(std::move(buffer));
        }
        catch (...)
        {
            return false;
        }
    }

    /*!
     * \brief Send a message buffer to the server asynchronously.
     * \param[in] message - Message buffer.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately, with no
     * success or failure reported, unlessa an exception is thrown. This
     * method gives best performance when sending.
     */
    bool SendMessageToServerAsync(defs::char_buf_cspan_t message)
    {
        try
        {
            // Do not need mutex here as we're not using the m_messageBuilder.
            return m_tcpClient.SendMessageToServerAsync(message);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a message buffer to the server synchronously.
     * \param[in] message - Message buffer.
     * \return Returns the success state of the send as a boolean.
     */
    bool SendMessageToServerSync(defs::char_buf_cspan_t message)
    {
        try
        {
            // Do not need mutex here as we're not using the m_messageBuilder.
            return m_tcpClient.SendMessageToServerSync(message);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Get number of unsent async messages.
     * \return Number of unsent messages
     */
    size_t NumberOfUnsentAsyncMessages() const
    {
        return m_tcpClient.NumberOfUnsentAsyncMessages();
    }
    /*!
     * \brief Get async sending stats.
     * \return Stats object
     */
    AsyncSendStats GetAsyncSendStats() const
    {
        return m_tcpClient.GetAsyncSendStats();
    }

private:
    /*! \brief Send message mutex. */
    mutable std::mutex m_sendMutex;
    /*! \brief Referece to our message builder object. */
    const MsgBldr& m_messageBuilder;
    /*! \brief General purpose TCP client object. */
    TcpClient m_tcpClient;
};

} // namespace tcp
} // namespace asio
} // namespace core_lib

#endif // TCPTYPEDCLIENT
