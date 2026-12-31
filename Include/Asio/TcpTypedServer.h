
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
 * \file TcpTypedServer.h
 * \brief File containing TCP typed server class declaration.
 */

#ifndef TCPTYPEDSERVER
#define TCPTYPEDSERVER

#include <mutex>
#include "TcpServer.h"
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
 * \brief A generic bi-directional TCP server.
 *
 * The template argument defines a message builder object that
 * must have an interface compatible with that of the class
 * asio::messages::MessageBuilder.
 *
 * This class forms the underpinnings of the SimpleTcpServer class.
 *
 * This is also the class to be used when the user wants to specify their own message builder type
 * and message header type.
 */
template <typename MsgBldr> class TcpTypedServer final
{
public:
    /*! \brief Default constructor - deleted. */
    TcpTypedServer() = delete;
    /*! \brief Copy constructor - deleted. */
    TcpTypedServer(const TcpTypedServer&) = delete;
    /*! \brief Copy assignment operator - deleted. */
    TcpTypedServer& operator=(const TcpTypedServer&) = delete;
    /*! \brief Move constructor - deleted. */
    TcpTypedServer(TcpTypedServer&&) = delete;
    /*! \brief Move assignment operator - deleted. */
    TcpTypedServer& operator=(TcpTypedServer&&) = delete;
    /*!
     * \brief Initialisation constructor.
     * \param[in] ioService - External boost IO service to manage ASIO.
     * \param[in] listenPort - Our listen port for all detected networks.
     * \param[in] checkBytesLeftToRead - Function object capable of decoding the message and
     *            computing how many bytes are left until a complete message.
     * \param[in] messageReceivedHandler - Function object capable of handling a received message
     * and dispatching it accordingly.
     * \param[in] messageBuilder - A const reference to our
     * persistent message builder object of type MsgBldr.
     * \param[in] settings - structure containing connection options and behavioural settings.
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
    TcpTypedServer(asio_compat::io_service_t& ioService,
	            uint16_t listenPort,
                const defs::check_bytes_left_to_read_t& checkBytesLeftToRead,
                const defs::message_received_handler_t& messageReceivedHandler,
                const MsgBldr& messageBuilder, TcpConnSettings const& settings = {},
                defs::message_received_handler_ex_t const& messageReceivedHandlerEx = {},
                defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx   = {})
        : m_messageBuilder{messageBuilder}
        , m_tcpServer{ioService,
                    listenPort,
                    checkBytesLeftToRead,
                    messageReceivedHandler,
                    settings,
                    messageReceivedHandlerEx,
                    checkBytesLeftToReadEx}
    {
    }
    /*!
     * \brief Initialisation constructor.
     * \param[in] listenPort - Our listen port for all detected networks.
     * \param[in] checkBytesLeftToRead - Function object capable of decoding the message and
     *            computing how many bytes are left until a complete message.
     * \param[in] messageReceivedHandler - Function object capable of handling a received message
     * and dispatching it accordingly.
     * \param[in] messageBuilder - A const reference to our
     * persistent message builder object of type MsgBldr.
     * \param[in] settings - structure containing connection options and behavioural settings.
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
    TcpTypedServer(uint16_t listenPort,
                const defs::check_bytes_left_to_read_t& checkBytesLeftToRead,
                const defs::message_received_handler_t& messageReceivedHandler,
                const MsgBldr& messageBuilder,
				TcpConnSettings const& settings = {},
                defs::message_received_handler_ex_t const& messageReceivedHandlerEx = {},
                defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx   = {})
        : m_messageBuilder{messageBuilder}
        , m_tcpServer{listenPort,
                    checkBytesLeftToRead,
                    messageReceivedHandler,
                    settings,
                     messageReceivedHandlerEx,
                    checkBytesLeftToReadEx}
    {
    }
    /*! \brief Default destructor. */
    ~TcpTypedServer() = default;
    /*!
     * \brief Optional function to set a callback to fire when a connection is closed.
     * \param[in] callback - The callback function
     */
    void SetOnCloseCallback(defs::on_close_t const& onClose)
    {
        m_tcpServer.SetOnCloseCallback(onClose);
    }
    /*!
     * \brief Retrieve this server's connection details for a given client.
     * \param[in] client - A client's connection details.
     * \return - Connection object describing target server's address and port.
     *
     * If no such client is known to the server then it returns { "0.0.0.0", listenPort}.
     *
     * Throws xUnknownConnectionError is remoteEnd is not valid.
     */
    defs::connection_t GetServerDetailsForClient(const defs::connection_t& client) const
    {
        return m_tcpServer.GetServerDetailsForClient(client);
    }
    /*!
     * \brief Retrieve this server's connection details for a given client.
     * \param[in] client - A client's connection details.
     * \return boolean to denote of conenction exists
     */
    bool ServerDetailsExistForClient(const defs::connection_t& client) const
    {
        return m_tcpServer.ServerDetailsExistForClient(client);
    }
    /*!
     * \brief Retrieve this server's listen port.
     * \return The listen port.
     */
    uint16_t ListenPort() const
    {
        return m_tcpServer.ListenPort();
    }
    /*!
     * \brief Retrieve this server's number of clients.
     * \return The number of clients.
     */
    size_t NumberOfClients() const
    {
        return m_tcpServer.NumberOfClients();
    }
    /*! \brief Manually close the acceptor.
     *
     * Note that this object is RAII so will automatically close the acceptor in its destructor.
     */
    void CloseAcceptor()
    {
        m_tcpServer.CloseAcceptor();
    }
    /*! \brief Manually open the acceptor. */
    void OpenAcceptor()
    {
        m_tcpServer.OpenAcceptor();
    }
    /*!
     * \brief Send a header-only message to a client asynchronously.
     * \param[in] client - Client connection details.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately.
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     * This method gives best performance when sending.
     */
    bool SendMessageToClientAsync(
        const defs::connection_t& client,
		int32_t messageId,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        try
        {
            auto messageBuffer = messages::BuildMessage(
                messageId, responseAddress, GetServerDetailsForClient(client), m_messageBuilder);
            return m_tcpServer.SendMessageToClientAsync(client, messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a header-only message to a client synchronously.
     * \param[in] client - Client connection details.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \return Returns the success state of the send as a boolean.
     */
    bool
    SendMessageToClientSync(const defs::connection_t& client,
	                    int32_t messageId,
                        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        try
        {
            auto messageBuffer = messages::BuildMessage(
                messageId, responseAddress, GetServerDetailsForClient(client), m_messageBuilder);
            return m_tcpServer.SendMessageToClientSync(client, messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a header-only message to all clients asynchronously.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where a client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately, with no
     * success or failure reported, unlessa an exception is thrown. This
     * method gives best performance when sending.
     */
    bool
    SendMessageToAllClients(int32_t messageId,
                            const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer =
                messages::BuildMessage(messageId,
                                       responseAddress,
                                       GetServerDetailsForClient(defs::NULL_CONNECTION),
                                       m_messageBuilder);
            m_tcpServer.SendMessageToAllClients(messageBuffer);
        }
        catch (...)
        {
            return false;
        }

        return true;
    }
    /*!
     * \brief Send a header plus message buffer to a client asynchronously.
     * \param[in] client - Client connection details.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] message - Message buffer.
     * \param[in] responseAddress - (Optional) The address and port where the client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \param[in] archiveType - Archive type used to when creating the messageBuffer. Depends on how
     * message buffer has been serialised.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately.
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     * This method gives best performance when sending.
     */
    bool SendMessageToClientAsync(
        const defs::connection_t& client,
		int32_t messageId,
		defs::char_buf_cspan_t message,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION,
        defs::eArchiveType        archiveType = defs::eArchiveType::raw) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        try
        {
            auto messageBuffer = messages::BuildMessage(message,
                                                        messageId,
                                                        responseAddress,
                                                        GetServerDetailsForClient(client),
                                                        m_messageBuilder,
                                                        archiveType);
            return m_tcpServer.SendMessageToClientAsync(client, messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a header plus message buffer to a client synchronously.
     * \param[in] client - Client connection details.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] message - Message buffer.
     * \param[in] responseAddress - (Optional) The address and port where the client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \param[in] archiveType - Archive type used to when creating the messageBuffer. Depends on how
     * message buffer has been serialised.
     * \return Returns the success state of the send as a boolean.
     */
    bool
    SendMessageToClientSync(const defs::connection_t& client,
                       int32_t messageId,
	                   defs::char_buf_cspan_t message,
                       const defs::connection_t& responseAddress = defs::NULL_CONNECTION,
                       defs::eArchiveType        archiveType = defs::eArchiveType::raw) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        try
        {
            auto messageBuffer = messages::BuildMessage(message,
                                                               messageId,
                                                               responseAddress,
                                                               GetServerDetailsForClient(client),
                                                               m_messageBuilder,
                                                               archiveType);
            return m_tcpServer.SendMessageToClientSync(client, messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a header plus message buffer to all clients asynchronously.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] message - Message buffer.
     * \param[in] responseAddress - (Optional) The address and port where a client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \param[in] archiveType - Archive type used to when creating the messageBuffer. Depends on how
     * message buffer has been serialised.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately, with no
     * success or failure reported, unlessa an exception is thrown. This
     * method gives best performance when sending.
     */
    bool
    SendMessageToAllClients(int32_t messageId,
                       defs::char_buf_cspan_t message,
                       const defs::connection_t& responseAddress = defs::NULL_CONNECTION,
                       defs::eArchiveType        archiveType = defs::eArchiveType::raw) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer =
                messages::BuildMessage(message,
                                       messageId,
                                       responseAddress,
                                       GetServerDetailsForClient(defs::NULL_CONNECTION),
                                       m_messageBuilder,
                                       archiveType);
            m_tcpServer.SendMessageToAllClients(messageBuffer);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
   /*!
     * \brief Send a full message to a client asynchronously.
     * \param[in] message - The message of type T to send behind the header serialized to an
     * boost::serialization-compatible archive of type A.
     * \param[in] client - Client connection details.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately.
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool SendMessageToClientAsync(
        const T& message,
		const defs::connection_t& client,
		int32_t messageId,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        try
        {
            auto messageBuffer =
                messages::BuildMessage<T, A, MsgBldr>(message,
                                                      messageId,
                                                      responseAddress,
                                                      GetServerDetailsForClient(client),
                                                      m_messageBuilder);
            return m_tcpServer.SendMessageToClientAsync(client, messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a full message to a client synchronously.
     * \param[in] message - The message of type T to send behind the header serialized to an
     * boost::serialization-compatible archive of type A.
     * \param[in] client - Client connection details.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the client should send a
     * response, the default value will mean the response address will point to this server socket.
     * \return Returns the success state of the send as a boolean.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool
    SendMessageToClientSync(const T& message,
	                    const defs::connection_t& client,
						int32_t messageId,
                        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);
        try
        {
            auto messageBuffer =
                messages::BuildMessage<T, A, MsgBldr>(message,
                                                      messageId,
                                                      responseAddress,
                                                      GetServerDetailsForClient(client),
                                                      m_messageBuilder);
            return m_tcpServer.SendMessageToClientSync(client, messageBuffer);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a full message to all clients asynchronously.
     * \param[in] message - The message of type T to send behind the header serialized to an
     * boost::serialization-compatible archive of type A.
     * \param[in] messageId - Unique message ID to insert into message header.
     * \param[in] responseAddress - (Optional) The address and port where the clients should send a
     * response, the default value will mean the response address will point to this server socket.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately, with no
     * success or failure reported, unlessa an exception is thrown.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool
    SendMessageToAllClients(const T& message,
	                    int32_t messageId,
                        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock(m_sendMutex);

        try
        {
            auto messageBuffer = messages::BuildMessage<T, A, MsgBldr>(
                message,
                messageId,
                responseAddress,
                GetServerDetailsForClient(defs::NULL_CONNECTION),
                m_messageBuilder);
            m_tcpServer.SendMessageToAllClients(messageBuffer);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a message buffer to a client asynchronously.
     * \param[in] client - Client connection details.
     * \param[in] message - Message buffer.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately.
     * return
     *	false indicates failure
     * 	true  means the message has been passed in to the io service to be sent out later,
     * 	      but does not indicate that the message has been sent out successfully.
     * This method gives best performance when sending.
     */
    bool SendMessageToClientAsync(const defs::connection_t&  client,
                                  defs::char_buf_cspan_t message) const
    {
        try
        {
            // Do not need mutex here as we're not using the m_messageBuilder.
            return m_tcpServer.SendMessageToClientAsync(client, message);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a message buffer to a client synchronously.
     * \param[in] client - Client connection details.
     * \param[in] message - Message buffer.
     */
    bool SendMessageToClientSync(const defs::connection_t&  client,
                                 defs::char_buf_cspan_t message) const
    {
        try
        {
            // Do not need mutex here as we're not using the m_messageBuilder.
            return m_tcpServer.SendMessageToClientSync(client, message);
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Send a message buffer to all clients asynchronously.
     * \param[in] message - Message buffer.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * This function is asynchronous so will return immediately, with no
     * success or failure reported, unlessa an exception is thrown. This
     * method gives best performance when sending.
     */
    bool SendMessageToAllClients(defs::char_buf_cspan_t message) const
    {
        try
        {
            // Do not need mutex here as we're not using the m_messageBuilder.
            m_tcpServer.SendMessageToAllClients(message);
            return true;
        }
        catch (...)
        {
            return false;
        }
    }
    
    /*!
     * \brief Build an frame in a leased TCP send buffer and post it to a client.
     * \param[in] client Target client's connection details.
     * \param[in] message Non-empty payload to copy after the HGL header.
     * \param[in] messageId Command ID to write into the header.
     * \param[in] responseAddress Address and port for replies. If set to
     *           defs::NULL_CONNECTION, uses the server's local endpoint for client.
     * \return True if the frame was posted for asynchronous sending. False if
     *         the payload is invalid, a lease is unavailable, or the frame
     *         could not be built or posted.
     * \note Pooling must be enabled and the complete frame must fit in one slot.
     */
    bool SendMessageToClientPooledAsync(
        const defs::connection_t& client, defs::char_buf_cspan_t message, int32_t messageId,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        const size_t headerBytes  = sizeof(defs::MessageHeader);
        const size_t maxWireBytes = (std::numeric_limits<uint32_t>::max)();

        if (message.empty() || message.size() > maxWireBytes - headerBytes)
        {
            return false;
        }

        std::lock_guard<std::mutex> lock{m_sendMutex};

        try
        {
            auto buffer = m_tcpServer.AcquireAsyncSendBuffer(client, headerBytes + message.size());

            if (!buffer)
            {
                return false;
            }

            const auto fallbackResponseAddress = (responseAddress == defs::NULL_CONNECTION)
                                                     ? GetServerDetailsForClient(client)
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

            return m_tcpServer.SendMessageToClientAsync(client, std::move(buffer));
        }
        catch (...)
        {
            return false;
        }
    }

    /*!
     * \brief Serialise an object, build its frame in a leased TCP send buffer,
     *        and post it to a client.
     *
     * The builder serialises the object into its scratch buffer, then acquires
     * destination storage once the exact frame size is known.
     *
     * \tparam T Type of the object to serialise.
     * \tparam A Output archive type. Defaults to serialize::archives::out_port_bin_t.
     * \param[in] client Target client's connection details.
     * \param[in] messageId Command ID to write into the header.
     * \param[in] message Object to serialise.
     * \param[in] responseAddress Address and port for replies. If set to
     *           defs::NULL_CONNECTION, uses the server's local endpoint for client.
     * \return True if the frame was posted for asynchronous sending. False if
     *         serialisation fails, a lease is unavailable, or the frame could
     *         not be built or posted.
     * \note Pooling must be enabled and the complete frame must fit in one slot.
     */
    template <typename T, typename A = serialize::archives::out_port_bin_t>
    bool SendMessageToClientPooledAsync(
        const defs::connection_t& client, int32_t messageId, const T& message,
        const defs::connection_t& responseAddress = defs::NULL_CONNECTION) const
    {
        std::lock_guard<std::mutex> lock{m_sendMutex};

        try
        {
            const auto fallbackResponseAddress = (responseAddress == defs::NULL_CONNECTION)
                                                     ? GetServerDetailsForClient(client)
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
                    buffer = m_tcpServer.AcquireAsyncSendBuffer(client, wireBytes);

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

            return m_tcpServer.SendMessageToClientAsync(client, std::move(buffer));
        }
        catch (...)
        {
            return false;
        }
    }
    /*!
     * \brief Get number of unsent async messages.
     * \param[in] client - Target connection details.
     * \return Number of unsent messages
     */
    size_t NumberOfUnsentAsyncMessages(const defs::connection_t& client) const
    {
        return m_tcpServer.NumberOfUnsentAsyncMessages(client);
    }
    
    /*!
     * \brief Get async sending stats.
     * \param[in] client - Target connection details.
     * \return Stats object
     */
    AsyncSendStats GetAsyncSendStats(const defs::connection_t& client) const
    {
        return m_tcpServer.GetAsyncSendStats(client);
    }

    /*!
     * \brief Tells if a given client is currently connected to the server
     * \param[in] target - Target connection details.
     * \return true if connected, false if not
     */
    bool IsConnected(const defs::connection_t& client) const
    {
        return m_tcpServer.IsConnected(client);
    }

private:
    /*! \brief Send message mutex. */
    mutable std::mutex m_sendMutex;
    /*! \brief Referece to our message builder object. */
    const MsgBldr& m_messageBuilder;
    /*! \brief General purpose TCP server object. */
    TcpServer m_tcpServer;
};

} // namespace tcp
} // namespace asio
} // namespace core_lib

#endif // TCPTYPEDCLIENT
