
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
 * \file SimpleTcpServer.cpp
 * \brief File containing the simple TCP server class definition.
 */

#include "Asio/SimpleTcpServer.h"

/*! \brief The core_lib namespace. */
namespace core_lib
{
/*! \brief The asio namespace. */
namespace asio
{
/*! \brief The tcp namespace. */
namespace tcp
{

// ****************************************************************************
// 'class SimpleTcpServer' definition
// ****************************************************************************
SimpleTcpServer::SimpleTcpServer(asio_compat::io_service_t& ioService,
                           uint16_t listenPort,
                           const defs::default_message_dispatcher_t& messageDispatcher,
                           SimpleTcpSettings const& settings)
    : m_messageHandler{messageDispatcher,
                       defs::DEFAULT_MAGIC_STRING,
                       settings.memPoolMsgCount,
                       settings.recvPoolMsgSize}
    , m_tcpTypedServer{ioService,
                       listenPort,
                       std::bind(&messages::MessageHandler::CheckBytesLeftToRead, &m_messageHandler,
                                 std::placeholders::_1),
                       std::bind(&messages::MessageHandler::MessageReceivedHandler,
                                 &m_messageHandler, std::placeholders::_1),
                       m_messageBuilder,
                       settings.connSettings,
                       defs::message_received_handler_ex_t(),
                       defs::check_bytes_left_to_read_ex_t()}
{
}

SimpleTcpServer::SimpleTcpServer(uint16_t listenPort,
                           const defs::default_message_dispatcher_t& messageDispatcher,
                           SimpleTcpSettings const& settings)
    : m_messageHandler{messageDispatcher,
                       defs::DEFAULT_MAGIC_STRING,
                       settings.memPoolMsgCount,
                       settings.recvPoolMsgSize}
    , m_tcpTypedServer{listenPort,
                       std::bind(&messages::MessageHandler::CheckBytesLeftToRead, &m_messageHandler,
                                 std::placeholders::_1),
                       std::bind(&messages::MessageHandler::MessageReceivedHandler,
                                 &m_messageHandler, std::placeholders::_1),
                       m_messageBuilder,
                       settings.connSettings,
                       defs::message_received_handler_ex_t(),
                       defs::check_bytes_left_to_read_ex_t()}
{
}

void SimpleTcpServer::SetOnCloseCallback(defs::on_close_t const& onClose)
{
    m_tcpTypedServer.SetOnCloseCallback(onClose);
}

auto SimpleTcpServer::GetServerDetailsForClient(const defs::connection_t& client) const
    -> defs::connection_t
{
    return m_tcpTypedServer.GetServerDetailsForClient(client);
}

bool SimpleTcpServer::ServerDetailsExistForClient(const defs::connection_t& client) const
{
    return m_tcpTypedServer.ServerDetailsExistForClient(client);
}

uint16_t SimpleTcpServer::ListenPort() const
{
    return m_tcpTypedServer.ListenPort();
}

size_t SimpleTcpServer::NumberOfClients() const
{
    return m_tcpTypedServer.NumberOfClients();
}

void SimpleTcpServer::CloseAcceptor()
{
    m_tcpTypedServer.CloseAcceptor();
}

void SimpleTcpServer::OpenAcceptor()
{
    m_tcpTypedServer.OpenAcceptor();
}

bool SimpleTcpServer::SendMessageToClientAsync(const defs::connection_t& client,
                                       int32_t messageId,
                                       const defs::connection_t& responseAddress) const
{
    return m_tcpTypedServer.SendMessageToClientAsync(client, messageId, responseAddress);
}

bool SimpleTcpServer::SendMessageToClientSync(const defs::connection_t& client,
                                      int32_t messageId,
                                      const defs::connection_t& responseAddress) const
{
    return m_tcpTypedServer.SendMessageToClientSync(client, messageId, responseAddress);
}

bool SimpleTcpServer::SendMessageToAllClients(int32_t messageId,
                                      const defs::connection_t& responseAddress) const
{
    return m_tcpTypedServer.SendMessageToAllClients(messageId, responseAddress);
}

bool SimpleTcpServer::SendMessageToClientAsync(const defs::connection_t& client,
                                       int32_t messageId,
                                       defs::char_buf_cspan_t message,
                                       const defs::connection_t& responseAddress,
                                       defs::eArchiveType        archiveType) const
{
    return m_tcpTypedServer.SendMessageToClientAsync(client, messageId, message, responseAddress, archiveType);
}

bool SimpleTcpServer::SendMessageToClientSync(const defs::connection_t& client,
									  int32_t messageId,
                                      defs::char_buf_cspan_t message,
                                      const defs::connection_t& responseAddress,
                                      defs::eArchiveType        archiveType) const
{
    return m_tcpTypedServer.SendMessageToClientSync(client, messageId, message, responseAddress, archiveType);
}

bool SimpleTcpServer::SendMessageToAllClients(int32_t messageId,
                                      defs::char_buf_cspan_t message,
                                      const defs::connection_t& responseAddress,
                                      defs::eArchiveType        archiveType) const
{
    return m_tcpTypedServer.SendMessageToAllClients(messageId, message, responseAddress, archiveType);
}

bool SimpleTcpServer::SendMessageToClientAsync(const defs::connection_t& client,
                                       defs::char_buf_cspan_t message) const
{
    return m_tcpTypedServer.SendMessageToClientAsync(client, message);
}

bool SimpleTcpServer::SendMessageToClientSync(const defs::connection_t& client,
                                      defs::char_buf_cspan_t message) const
{
    return m_tcpTypedServer.SendMessageToClientSync(client, message);
}

bool SimpleTcpServer::SendMessageToClientPooledAsync(
    const defs::connection_t& client, defs::char_buf_cspan_t message, int32_t messageId,
    const defs::connection_t& responseAddress) const
{
    return m_tcpTypedServer.SendMessageToClientPooledAsync(
        client, message, messageId,responseAddress);
}

bool SimpleTcpServer::SendMessageToAllClients(defs::char_buf_cspan_t message) const
{
    return m_tcpTypedServer.SendMessageToAllClients(message);
}

size_t SimpleTcpServer::NumberOfUnsentAsyncMessages(const defs::connection_t& client) const
{
    return m_tcpTypedServer.NumberOfUnsentAsyncMessages(client);
}

AsyncSendStats SimpleTcpServer::GetAsyncSendStats(const defs::connection_t& client) const
{
    return m_tcpTypedServer.GetAsyncSendStats(client);
}

bool SimpleTcpServer::IsConnected(const defs::connection_t& client) const
{
    return m_tcpTypedServer.IsConnected(client);
}

messages::MessagePoolStatistics SimpleTcpServer::GetRecvPoolStats() const
{
    return m_messageHandler.GetMessagePoolStats();
}

void SimpleTcpServer::ResetRecvPoolStats()
{
    m_messageHandler.ResetMessagePoolStats();
}

} // namespace tcp
} // namespace asio
} // namespace core_lib
