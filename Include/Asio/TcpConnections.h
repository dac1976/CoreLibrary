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
 * \file TcpConnections.h
 * \brief File containing TCP connections class declaration.
 */

#ifndef TCPCONNECTIONS
#define TCPCONNECTIONS

#include "AsioDefines.h"
#include "TcpConnection.h"
#include <map>
#include <mutex>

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
 * \brief TCP connections class to manage the TcpConnection objects.
 *
 * This class is the one of the fundamental building blocks for the other TCP networking classes.
 */
class CORE_LIBRARY_DLL_SHARED_API TcpConnections final
{
public:
    /*! \brief Default constructor. */
    TcpConnections() = default;
    /*! \brief Default desctructor. */
    ~TcpConnections() = default;
    /*! \brief Copy constructor - deleted. */
    TcpConnections(const TcpConnections&) = delete;
    /*! \brief Copy assignment operator - deleted. */
    TcpConnections& operator=(const TcpConnections&) = delete;
    /*! \brief Move constructor - deleted. */
    TcpConnections(TcpConnections&&) = delete;
    /*! \brief Move assignment operator - deleted. */
    TcpConnections& operator=(TcpConnections&&) = delete;
    /*!
     * \brief Optional function to set a callback to fire when a connection is closed.
     * \param[in] callback - The callback function
     */
    void SetOnCloseCallback(defs::on_close_t const& onClose);
    /*!
     * \brief Add a connection.
     * \param[in] endpoint - Endpoint associated with the connection object.
     * \param[in] connection - Shared pointer to connection object.
     */
    void Add(defs::connection_t const& endpoint, const defs::tcp_conn_ptr_t& connection);
    /*!
     * \brief Remove a connection.
     * \param[in] connection - Shared pointer to connection object.
     */
    void Remove(const defs::tcp_conn_ptr_t& connection);
    /*!
     * \brief Get the number of connections.
     * \return Number of connections.
     */
    size_t Size() const;
    /*!
     * \brief Is the connection map empty?
     * \return True if empty, false otherwise.
     */
    bool Empty() const;
    /*! \brief Close all connections. */
    void CloseConnections();
    /*!
     * \brief Send an asynchronous message.
     * \param[in] target - Target connection details.
     * \param[in] message - Message buffer to send.
     * \return Returns true if posted async message, retruns false if failed to post message.
     */
    bool SendMessageAsync(const defs::connection_t& target, defs::char_buf_cspan_t message) const;
    /*!
     * \brief Acquire the next avaiable send buffer fro mthe async send pool to use in external
     * caller to build message.
     * \param[in] target - Target connection details.
     * \param[in] wireBytes - required message size.
     * \return SendBUffer object.
     *
     * NOTE: this apprach is more performant then the usual send async because it allows the
     * external caller to fill the TcpConnection message pool item's memory directly, reducing
     * temporary buffers and copying.
     */
    TcpConnection::SendBuffer AcquireAsyncSendBuffer(const defs::connection_t& target,
                                                     size_t                    wireBytes);
    /*!
     * \brief Send using TCP async a filled out SendBuffer.
     * \param[in] message - Message buffer to send; must be passed in as std::move(buffer).
     * \return Success flag
     *
     * NOTE: this apprach is more performant then the usual send async because it allows the
     * external caller to fill the TcpConnection message pool item's memory directly, reducing
     * temporary buffers and copying.
     */
    bool SendMessageAsync(const defs::connection_t& target, TcpConnection::SendBuffer buffer);
    /*!
     * \brief Send a synchronous message.
     * \param[in] target - Target connection details.
     * \param[in] message - Message buffer to send.
     * \return True if sent successfully, false otherwise.
     */
    bool SendMessageSync(const defs::connection_t& target, defs::char_buf_cspan_t message) const;
    /*!
     * \brief Send an asynchronous message to all connections.
     * \param[in] message - Message buffer to send.
     */
    void SendMessageToAll(defs::char_buf_cspan_t message) const;
    /*!
     * \brief Get the connection details for one of the remote connections.
     * \param[in] remoteEnd - Remote end's connection details.
     * \return Connection details for remote end.
     *
     * Throws xUnknownConnectionError is remoteEnd is not valid.
     */
    defs::connection_t GetLocalEndForRemoteEnd(const defs::connection_t& remoteEnd) const;
    /*!
     * \brief Get the connection details for one of the remote connections.
     * \param[in] remoteEnd - Remote end's connection details.
     * \return boolean to say if connection exists.
     */
    bool LocalEndExistsForRemoteEnd(const defs::connection_t& remoteEnd) const;
    /*!
     * \brief Get number of unsent async messages.
     * \param[in] target - Target connection details.
     * \return Number of unsent messages
     */
    size_t NumberOfUnsentAsyncMessages(const defs::connection_t& target) const;
    /*!
     * \brief Get async sending stats.
     * \param[in] target - Target connection details.
     * \return Stats object
     */
    AsyncSendStats GetAsyncSendStats(const defs::connection_t& target) const;

    /*!
     * \brief Tells if a given client is currently connected ot the server
     * \param[in] target - Target connection details.
     * \return true if connected, false if not
     */
    bool IsConnected(const defs::connection_t& client) const;

private:
    /*! \brief Access mutex for thread safety. */
    mutable std::mutex m_mutex;
    /*! \brief Typedef to our connection map type. */
    using tcp_conn_map = std::map<defs::connection_t, defs::tcp_conn_ptr_t>;
    /*! \brief The connections map. */
    tcp_conn_map m_connections;
    /*! \brief On close callback. */
    defs::on_close_t m_onClose;
};

} // namespace tcp
} // namespace asio
} // namespace core_lib

#endif // TCPCONNECTIONS
