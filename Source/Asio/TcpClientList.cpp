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
 * \file TcpClientList.cpp
 * \brief File containing TCP client list class definition.
 */
#include "Asio/TcpClientList.h"
#include "Asio/TcpClient.h"

namespace core_lib
{
namespace asio
{
namespace tcp
{

TcpClientList::TcpClientList(asio_compat::io_service_t& ioService,
                        defs::check_bytes_left_to_read_t const& checkBytesLeftToRead,
                        defs::message_received_handler_t const& messageReceivedHandler,
                        TcpConnSettings const& settings,
                        defs::message_received_handler_ex_t const& messageReceivedHandlerEx,
                        defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx)
    : m_ioServicePtr(&ioService)
    , m_settings(settings)
    , m_checkBytesLeftToRead(checkBytesLeftToRead)
    , m_checkBytesLeftToReadEx(checkBytesLeftToReadEx)
    , m_messageReceivedHandler(messageReceivedHandler)
    , m_messageReceivedHandlerEx(messageReceivedHandlerEx)
{
}

TcpClientList::TcpClientList(defs::check_bytes_left_to_read_t const& checkBytesLeftToRead,
					    defs::message_received_handler_t const& messageReceivedHandler,
					    TcpConnSettings const& settings,
					    defs::message_received_handler_ex_t const& messageReceivedHandlerEx,
					    defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx)
    : m_settings(settings)
    , m_checkBytesLeftToRead(checkBytesLeftToRead)
    , m_checkBytesLeftToReadEx(checkBytesLeftToReadEx)
    , m_messageReceivedHandler(messageReceivedHandler)
    , m_messageReceivedHandlerEx(messageReceivedHandlerEx)
{
}

TcpClientList::~TcpClientList()
{
    try
    {
        CloseConnections();
    }
    catch (...)
    {
        // Best-effort destructor cleanup.
    }
}

auto TcpClientList::ServerConnection(defs::connection_t const& clientConn) const
    -> defs::connection_t
{
    defs::connection_t server{defs::NULL_CONNECTION};

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);

        for (auto& client : m_clientMap)
        {
            if (clientConn == client.second->GetClientDetailsForServer())
            {
                server = client.second->ServerConnection();
                break;
            }
        }
    }

    return server;
}

bool TcpClientList::Connected(defs::connection_t const& server) const
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);
        clientPtr = FindTcpClient(server);
    }

    if (clientPtr)
    {
        return clientPtr->Connected();
    }

    return false;
}

auto TcpClientList::GetClientDetailsForServer(defs::connection_t const& server) const
    -> defs::connection_t
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);
        clientPtr = FindTcpClient(server);
    }

    if (clientPtr)
    {
        return clientPtr->GetClientDetailsForServer();
    }

    return defs::NULL_CONNECTION;
}

void TcpClientList::CloseConnection(defs::connection_t const& server)
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock{m_mapMutex};
        auto                        it = m_clientMap.find(server);

        if (it == m_clientMap.end())
        {
            return;
        }

        clientPtr = it->second;
        m_clientMap.erase(it);
    }

    if (clientPtr)
    {
        clientPtr->CloseConnection();
    }
}

void TcpClientList::CloseConnections()
{
    client_map_t clients;

    {
        std::lock_guard<std::mutex> lock{m_mapMutex};
        clients.swap(m_clientMap);
    }

    for (auto const& entry : clients)
    {
        entry.second->CloseConnection();
    }
}

bool TcpClientList::CreateConnectionToServer(defs::connection_t const& server)
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);

        clientPtr = FindTcpClient(server);

        if (!clientPtr)
        {
            clientPtr = CreateTcpClient(server);
        }
    }

    return static_cast<bool>(clientPtr);
}

bool TcpClientList::SendMessageToServerAsync(defs::connection_t const& server,
                                             defs::char_buf_cspan_t    message)
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);
        clientPtr = FindTcpClient(server);

        if (!clientPtr)
        {
            clientPtr = CreateTcpClient(server);
        }
    }

    if (clientPtr)
    {
        return clientPtr->SendMessageToServerAsync(message);
    }

    return false;
}

TcpConnection::SendBuffer TcpClientList::AcquireAsyncSendBuffer(defs::connection_t const& server,
                                                                size_t                    wireBytes)
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);

        clientPtr = FindTcpClient(server);

        if (!clientPtr)
        {
            clientPtr = CreateTcpClient(server);
        }
    }

    if (clientPtr)
    {
        return clientPtr->AcquireAsyncSendBuffer(wireBytes);
    }

    return {};
}

bool TcpClientList::SendMessageToServerAsync(defs::connection_t const& server,
                                             TcpConnection::SendBuffer buffer)
{
    if (!buffer)
    {
        return false;
    }

    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock{m_mapMutex};
        clientPtr = FindTcpClient(server);
    }

    if (clientPtr)
    {
        return clientPtr->SendMessageToServerAsync(std::move(buffer));
    }

    return false;
}

bool TcpClientList::SendMessageToServerSync(defs::connection_t const& server,
                                            defs::char_buf_cspan_t    message)
{

    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);

        clientPtr = FindTcpClient(server);

        if (!clientPtr)
        {
            clientPtr = CreateTcpClient(server);
        }
    }

    if (clientPtr)
    {
        return clientPtr->SendMessageToServerSync(message);
    }

    return false;
}

auto TcpClientList::CreateTcpClient(defs::connection_t const& server) -> client_ptr_t
{
    client_ptr_t clientPtr;

    if (m_ioServicePtr != nullptr)
    {
        clientPtr = std::make_shared<TcpClient>(*m_ioServicePtr,
                                                server,
                                                m_checkBytesLeftToRead,
                                                m_messageReceivedHandler,
                                                m_settings,
                                                m_messageReceivedHandlerEx,
                                                m_checkBytesLeftToReadEx);
    }
    else
    {
        clientPtr = std::make_shared<TcpClient>(server,
                                                m_checkBytesLeftToRead,
                                                m_messageReceivedHandler,
                                                m_settings,
                                                m_messageReceivedHandlerEx,
                                                m_checkBytesLeftToReadEx);
    }

    m_clientMap[server] = clientPtr;
    return clientPtr;
}

auto TcpClientList::FindTcpClient(defs::connection_t const& server) const -> client_ptr_t
{
    auto         clientItr = m_clientMap.find(server);
    client_ptr_t clientPtr;

    if (clientItr != m_clientMap.end())
    {
        clientPtr = clientItr->second;
    }

    return clientPtr;
}

void TcpClientList::ClearList()
{
    client_map_t clients;

    {
        std::lock_guard<std::mutex> lock{m_mapMutex};
        clients.swap(m_clientMap);
    }
}

void TcpClientList::GetServerList(std::list<defs::connection_t>& serverDetailsList) const
{
    serverDetailsList.clear();

    std::lock_guard<std::mutex> lock(m_mapMutex);

    for (auto const& clientItr : m_clientMap)
    {
        serverDetailsList.push_back(clientItr.first);
    }
}

auto TcpClientList::GetServerList() const -> std::vector<defs::connection_t>
{
    std::vector<defs::connection_t> serverDetailsList;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);

        for (auto const& clientItr : m_clientMap)
        {
            serverDetailsList.emplace_back(clientItr.first);
        }
    }

    return serverDetailsList;
}

size_t TcpClientList::NumberOfUnsentAsyncMessages(const defs::connection_t& server) const
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);
        clientPtr = FindTcpClient(server);
    }

    if (clientPtr)
    {
        return clientPtr->NumberOfUnsentAsyncMessages();
    }

    return 0;
}

AsyncSendStats TcpClientList::GetAsyncSendStats(const defs::connection_t& server) const
{
    client_ptr_t clientPtr;

    {
        std::lock_guard<std::mutex> lock(m_mapMutex);
        clientPtr = FindTcpClient(server);
    }

    if (clientPtr)
    {
        return clientPtr->GetAsyncSendStats();
    }

    return AsyncSendStats{};
}

} // namespace tcp
} // namespace asio
} // namespace core_lib
