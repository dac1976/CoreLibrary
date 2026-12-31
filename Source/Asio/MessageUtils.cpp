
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
 * \file MessageUtils.cpp
 * \brief File containing message utils definitions.
 */

#include "Asio/MessageUtils.h"
#include <cassert>
#include <cstdio>
#include <stdexcept>
#ifdef USE_EXPLICIT_MOVE_
#include <utility>
#endif
#include <boost/throw_exception.hpp>
#include "DebugLog/DebugLogging.h"
#include "StringUtils/StringUtils.h"
#include "Asio/MemoryUtils.hpp"

/*! \brief The core_lib namespace. */
namespace core_lib
{
/*! \brief The asio namespace. */
namespace asio
{
/*! \brief The tcp namespace. */
namespace messages
{

constexpr size_t MESSAGE_LENGTH_OFFSET = sizeof(defs::MessageHeader) - sizeof(uint32_t);

// ****************************************************************************
// 'class MessageHandler' definition
// ****************************************************************************

#ifdef USE_DEFAULT_CONSTRUCTOR_
MessageHandler::MessageHandler()
    : m_magicString(defs::DEFAULT_MAGIC_STRING)
    , m_msgPool(std::make_shared<msg_pool_t>(0, defs::RECV_POOL_DEFAULT_MSG_SIZE))
{
}
#endif

#ifdef USE_EXPLICIT_MOVE_
MessageHandler::MessageHandler(MessageHandler&& mh)
    : m_magicString(defs::DEFAULT_MAGIC_STRING)
    , m_msgPool(std::make_shared<msg_pool_t>(0, defs::RECV_POOL_DEFAULT_MSG_SIZE))
{
    *this = std::move(mh);
}

MessageHandler& MessageHandler::operator=(MessageHandler&& mh)
{
    std::swap(m_messageDispatcher, mh.m_messageDispatcher);
    m_magicString.swap(mh.m_magicString);
    m_msgPool.swap(mh.m_msgPool);
}
#endif

MessageHandler::MessageHandler(const defs::default_message_dispatcher_t& messageDispatcher,
                               std::string_view magicString, size_t memPoolMsgCount,
                               size_t defaultMsgSize)
    : m_messageDispatcher(messageDispatcher)
    , m_magicString(magicString)
    , m_msgPool(std::make_shared<msg_pool_t>(memPoolMsgCount, defaultMsgSize))
{
}

size_t MessageHandler::CheckBytesLeftToRead(defs::char_buf_cspan_t message) const
{
    if (!CheckMessage(message))
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_WARNING("CheckBytesLeftToRead has not found complete header, "
                                 << sizeof(defs::MessageHeader) - message.size()
                                 << " bytes left to read for full header");
#endif
        return sizeof(defs::MessageHeader) - message.size();
    }

    if (std::strncmp(m_magicString.c_str(), message.data(), defs::MAGIC_STRING_LEN) != 0)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR(
            "Magic string error, received: "
            << string_utils::SafeConvertCharArrayToStdString(message.data(), defs::MAGIC_STRING_LEN)
            << ", expected: " << m_magicString);
#endif
        return std::numeric_limits<size_t>::max();
    }

    uint32_t totalLength;
    std::memcpy(&totalLength, message.data() + MESSAGE_LENGTH_OFFSET, sizeof(totalLength));

	auto msgSize = static_cast<uint32_t>(message.size());

    if (totalLength < msgSize)
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Message length error, header length field ("
                               << totalLength << ") < physical message size (" << message.size()
                               << ")");
#endif
        return std::numeric_limits<size_t>::max();
    }

    return static_cast<size_t>(totalLength - msgSize);
}

void MessageHandler::MessageReceivedHandler(defs::char_buf_cspan_t message) const
{
    if (!CheckMessage(message))
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Incomplete message header");
#endif
    }

	uint32_t totalLength;
    std::memcpy(&totalLength, message.data() + MESSAGE_LENGTH_OFFSET, sizeof(totalLength));

    auto hdrLength       = static_cast<uint32_t>(defs::MESSAGE_HEADER_LEN);
    auto requiredLength  = totalLength > hdrLength ? totalLength - hdrLength : 0;
    auto receivedMessage = m_msgPool->Acquire(requiredLength);

    if (!TryConvertToPod<defs::MessageHeader>(receivedMessage->header, message))
    {
#if defined(USE_SOCKET_DEBUG)
        DEBUG_MESSAGE_EX_ERROR("Failed to convert first 80 bytes of buffer to HGL_MSG_HDR");
#endif
        return;
    }

    if (requiredLength > 0)
    {
        receivedMessage->body.resize(requiredLength);
        std::memcpy(receivedMessage->body.data(), message.data() + defs::MESSAGE_HEADER_LEN, requiredLength);
    }
	else
	{
		receivedMessage->body.clear();
	}

    m_messageDispatcher(receivedMessage);
}

MessagePoolStatistics MessageHandler::GetMessagePoolStats() const
{
    return m_msgPool ? m_msgPool->GetStatistics() : MessagePoolStatistics{};
}

void MessageHandler::ResetMessagePoolStats()
{
    if (m_msgPool)
    {
        m_msgPool->ResetStatistics();
    }
}

bool MessageHandler::CheckMessage(defs::char_buf_cspan_t message)
{
    return message.size() >= sizeof(defs::MessageHeader);
}

// ****************************************************************************
// Utility functions
// ****************************************************************************

constexpr const char ARCH_BIN[]{"binary"};
constexpr const char ARCH_PORTBIN[]{"portableBinary"};
constexpr const char ARCH_JSON[]{"json"};
constexpr const char ARCH_XML[]{"xml"};
constexpr const char ARCH_PROTOBUF[]{"protobuf"};
constexpr const char ARCH_FLATBUFFER[]{"flatBuffer"};
constexpr const char ARCH_MSGPACK[]{"messagePack"};
constexpr const char ARCH_RAW[]{"raw"};
constexpr const char ARCH_NULL[]{""};

std::string_view ArchiveTypeToString(defs::eArchiveType archiveType)
{
    switch (archiveType)
    {
    case defs::eArchiveType::binary:
        return ARCH_BIN;
    case defs::eArchiveType::portableBinary:
        return ARCH_PORTBIN;
    case defs::eArchiveType::raw:
        return ARCH_RAW;
    case defs::eArchiveType::json:
        return ARCH_JSON;
    case defs::eArchiveType::xml:
        return ARCH_XML;
    case defs::eArchiveType::protobuf:
        return ARCH_PROTOBUF;
    case defs::eArchiveType::flatBuffer:
        return ARCH_FLATBUFFER;
	case defs::eArchiveType::messagePack:
        return ARCH_MSGPACK;
    }

    return ARCH_NULL;
}

defs::eArchiveType StringToArchiveType(std::string_view archiveName)
{
    defs::eArchiveType archiveType;

    if (archiveName == ARCH_BIN)
    {
        archiveType = defs::eArchiveType::binary;
    }
    else if (archiveName == ARCH_PORTBIN)
    {
        archiveType = defs::eArchiveType::portableBinary;
    }
    else if (archiveName == ARCH_RAW)
    {
        archiveType = defs::eArchiveType::raw;
    }
    else if (archiveName == ARCH_JSON)
    {
        archiveType = defs::eArchiveType::json;
    }
    else if (archiveName == ARCH_XML)
    {
        archiveType = defs::eArchiveType::xml;
    }
    else if (archiveName == ARCH_PROTOBUF)
    {
        archiveType = defs::eArchiveType::protobuf;
    }
    else if (archiveName == ARCH_FLATBUFFER)
    {
        archiveType = defs::eArchiveType::flatBuffer;
    }
	else if (archiveName == ARCH_MSGPACK)
    {
        archiveType = defs::eArchiveType::messagePack;
    }
    else
    {
        archiveType = defs::eArchiveType::raw;
    }

    return archiveType;
}

void FillHeader(std::string_view magicString, defs::eArchiveType archiveType, int32_t messageId,
                const defs::connection_t& responseAddress, uint32_t messageLength,
                defs::MessageHeader& header)
{
    assert(magicString.size() < defs::MAGIC_STRING_LEN);

    if (magicString.size() >= defs::MAGIC_STRING_LEN)
    {
        BOOST_THROW_EXCEPTION(std::length_error("magic string too long"));
    }

    assert(responseAddress.first.size() < defs::RESPONSE_ADDRESS_LEN);

    if (responseAddress.first.size() >= defs::RESPONSE_ADDRESS_LEN)
    {
        BOOST_THROW_EXCEPTION(std::length_error("response address too long"));
    }

#if defined(_MSC_VER) && (_MSC_VER < 1900)
    std::sprintf(static_cast<char*>(header.magicString), "%s", magicString.data());
    std::sprintf(static_cast<char*>(header.responseAddress), "%s", responseAddress.first.data());
#else
    std::snprintf(static_cast<char*>(header.magicString),
                  sizeof(header.magicString),
                  "%s",
                  magicString.data());
    std::snprintf(static_cast<char*>(header.responseAddress),
                  sizeof(header.responseAddress),
                  "%s",
                  responseAddress.first.c_str());
#endif
    header.responsePort = responseAddress.second;
    header.messageId    = messageId;
    header.archiveType  = archiveType;
    header.totalLength  = static_cast<uint32_t>(sizeof(defs::MessageHeader)) + messageLength;
}

// ****************************************************************************
// 'class MessageBuilder' definition
// ****************************************************************************

#ifdef USE_DEFAULT_CONSTRUCTOR_
MessageBuilder::MessageBuilder()
    : m_magicString(defs::DEFAULT_MAGIC_STRING)
{
}
#endif

#ifdef USE_EXPLICIT_MOVE_
MessageBuilder::MessageBuilder(MessageBuilder&& mb)
    : m_magicString(defs::DEFAULT_MAGIC_STRING)
{
    *this = std::move(mb);
}

MessageBuilder& MessageBuilder::operator=(MessageBuilder&& mb)
{
    m_magicString.swap(mb.m_magicString);
}
#endif

MessageBuilder::MessageBuilder(std::string_view magicString)
    : m_magicString(magicString)
{
}

auto MessageBuilder::Build(int32_t messageId, const defs::connection_t& responseAddress) const
    -> defs::char_buf_cspan_t
{
    // Resize message buffer.
    auto totalLength = sizeof(defs::MessageHeader);
    m_messageBuffer.resize(totalLength);

    defs::MessageHeader* header = reinterpret_cast<defs::MessageHeader*>(m_messageBuffer.data());
    FillHeader(m_magicString, defs::eArchiveType::raw, messageId, responseAddress, 0, *header);

    return m_messageBuffer;
}

auto MessageBuilder::Build(defs::char_buf_cspan_t message, int32_t messageId,
                           const defs::connection_t& responseAddress,
                           defs::eArchiveType archiveType) const -> defs::char_buf_cspan_t
{
    if (message.empty())
    {
        BOOST_THROW_EXCEPTION(std::runtime_error("message is empty"));
    }

    // Resize message buffer.
    auto totalLength = sizeof(defs::MessageHeader) + message.size();
    m_messageBuffer.resize(totalLength);

    // Fill header.
    defs::MessageHeader* header = reinterpret_cast<defs::MessageHeader*>(m_messageBuffer.data());
    FillHeader(m_magicString,
               archiveType,
               messageId,
               responseAddress,
               static_cast<uint32_t>(message.size()),
               *header);

    auto writePosIter = std::next(m_messageBuffer.begin(), sizeof(defs::MessageHeader));
    std::copy(message.data(), message.data() + message.size(), writePosIter);

    return m_messageBuffer;
}

bool MessageBuilder::BuildInto(defs::char_buf_span_t destination, defs::char_buf_cspan_t message,
                               int32_t messageId,
                               const defs::connection_t& responseAddress,
                               defs::eArchiveType        archiveType) const
{
    const size_t headerBytes = sizeof(defs::MessageHeader);

    if (message.empty() || destination.size() < headerBytes ||
        destination.size() - headerBytes != message.size() ||
        destination.size() > (std::numeric_limits<uint32_t>::max)())
    {
        return false;
    }

    defs::MessageHeader header{};
	
	FillHeader(m_magicString,
               archiveType,
               messageId,
               responseAddress,
               static_cast<uint32_t>(destination.size()),
               header);

    std::memcpy(destination.data(), &header, headerBytes);
    std::memcpy(destination.data() + headerBytes, message.data(), message.size());

    return true;
}

} // namespace messages
} // namespace asio
} // namespace core_lib
