#ifndef DISABLE_ASIO_TESTS

#include <cstring>
#include <algorithm>
#include <iterator>
#include <numeric>

#include "Threads/EventThread.h"
#include "Serialization/SerializeToVector.h"
#include "Asio/TcpServer.h"
#include "Asio/TcpClient.h"
#include "Asio/TcpTypedServer.h"
#include "Asio/TcpTypedClient.h"
#include "Asio/SimpleTcpServer.h"
#include "Asio/SimpleTcpClient.h"
#include "Asio/UdpReceiver.h"
#include "Asio/UdpSender.h"
#include "Asio/UdpTypedSender.h"
#include "Asio/SimpleUdpSender.h"
#include "Asio/SimpleUdpReceiver.h"
#include "Asio/MulticastReceiver.h"
#include "Asio/MulticastSender.h"
#include "Asio/MulticastTypedSender.h"
#include "Asio/SimpleMulticastReceiver.h"
#include "Asio/SimpleMulticastSender.h"
#include "Asio/NetworkUtils.h"
#include <cereal/types/string.hpp>
#include "gtest/gtest.h"
#include "gtest_cout.h"

using namespace core_lib::asio;
using namespace core_lib::asio::defs;
using namespace core_lib::asio::tcp;
using namespace core_lib::asio::udp;
using namespace core_lib::serialize;
using namespace core_lib;
using namespace core_lib::net_utils;
using namespace core_lib::threads;
using namespace core_lib::asio::messages;

// NOTE: Change these 2 match 2 adapter addresses o the test PC
const std::string ADDRESS_ONE = "160.50.0.1";
const std::string ADDRESS_TWO = "160.51.0.1";

const std::string NETMASK_ONE = "255.255.0.0";
const std::string NETMASK_TWO = "255.255.0.0";

const std::string ADAPTER_ONE = "LOOPBACK1";
const std::string ADAPTER_TWO = "LOOPBACK2";

// ****************************************************************************
// Helper classes/functions
// ****************************************************************************

#pragma pack(push, 1)
struct MyHeader
{
    char         magicString[16];
    int          command{1};
    unsigned int totalLength{sizeof(*this)};

    MyHeader()
    {
#if BOOST_COMP_MSVC
        strncpy_s(magicString, sizeof(magicString), "MyHeader", 8);
        magicString[8] = 0;
#else
        strncpy(magicString, "MyHeader", sizeof(magicString));
        magicString[strlen("MyHeader")] = 0;
#endif
    }
};
#pragma pack(pop)

struct MyMessage
{
    std::string         name;
    std::vector<double> data;

    bool operator==(const MyMessage& m) const
    {
        return (name == m.name) && (data == m.data);
    }

    void FillMessage(size_t length = 5)
    {
        name = "MyMessage";
        data.resize(length);
        std::iota(data.begin(), data.end(), 1.0);
    }

    template <class Archive> void serialize(Archive& ar, const unsigned int /*version*/)
    {
#if defined(USE_BOOST_SERIALIZATION)
        ar& BOOST_SERIALIZATION_NVP(name);
        ar& BOOST_SERIALIZATION_NVP(data);
#else
        ar(CEREAL_NVP(name));
        ar(CEREAL_NVP(data));
#endif
    }
};

char_buffer_t BuildMessage()
{
    MyHeader  header;
    MyMessage myMessage;
    myMessage.FillMessage();
    char_buffer_t body = ToCharVector(myMessage);
    header.totalLength += static_cast<unsigned int>(body.size());
    const char*   headCharBuf = reinterpret_cast<const char*>(&header);
    char_buffer_t message;
    std::copy(headCharBuf, headCharBuf + sizeof(header), std::back_inserter(message));
    std::copy(body.begin(), body.end(), std::back_inserter(message));
    return message;
}

class MessageReceiver
{
public:
    static size_t CheckBytesLeftToRead(char_buf_cspan_t message)
    {
        CheckMessage(message);

        const MyHeader* pHeader = reinterpret_cast<const MyHeader*>(&message.front());

        if (std::string(pHeader->magicString) != "MyHeader")
        {
            throw std::runtime_error("cannot find magic string");
        }

        if (pHeader->totalLength < message.size())
        {
            throw std::length_error("invalid total length in header");
        }

        return pHeader->totalLength - message.size();
    }

    void MessageReceivedHandler(char_buf_cspan_t message)
    {
        CheckMessage(message);

        {
            char_buffer_t body(message.begin() + sizeof(MyHeader), message.end());
            m_myMessage = DeserializeMessage<MyMessage>(body, eArchiveType::portableBinary);

            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_messageCounter;
        }

        m_messageEvent.Signal();
    }

    bool WaitForMessage(const size_t milliseconds)
    {
        return m_messageEvent.WaitForTime(static_cast<unsigned int>(milliseconds));
    }

    const MyMessage& Message() const
    {
        return m_myMessage;
    }

    size_t MessageCount() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_messageCounter;
    }

private:
    mutable std::mutex m_mutex;
    SyncEvent          m_messageEvent;
    MyMessage          m_myMessage;
    size_t             m_messageCounter{0};

    static void CheckMessage(char_buf_cspan_t message)
    {
        if (message.size() < sizeof(MyHeader))
        {
            throw std::length_error("message buffer contains too few bytes");
        }
    }
};

struct MyLargeMessage
{
    std::string         name;
    std::vector<double> data;

    bool operator==(const MyLargeMessage& m) const
    {
        return (name == m.name) && (data == m.data);
    }

    void FillMessage(size_t length = 100000)
    {
        name = "MyLargeMessage";
        data = std::vector<double>(length);

        size_t chunkLen = length / 4;

        for (size_t i = 0; i < chunkLen; ++i)
        {
            data[i] = 1.0;
        }

        for (size_t i = chunkLen; i < 2 * chunkLen; ++i)
        {
            data[i] = 2.0;
        }

        for (size_t i = 2 * chunkLen; i < 3 * chunkLen; ++i)
        {
            data[i] = 3.0;
        }

        for (size_t i = 3 * chunkLen; i < length; ++i)
        {
            data[i] = 4.0;
        }
    }

    template <class Archive> void serialize(Archive& ar, const unsigned int /*version*/)
    {
#if defined(USE_BOOST_SERIALIZATION)
        ar& BOOST_SERIALIZATION_NVP(name);
        ar& BOOST_SERIALIZATION_NVP(data);
#else
        ar(CEREAL_NVP(name));
        ar(CEREAL_NVP(data));
#endif
    }
};

char_buffer_t BuildLargeMessage(size_t length = 100000)
{
    MyHeader       header;
    MyLargeMessage myMessage;
    myMessage.FillMessage(length);
    char_buffer_t body = ToCharVector(myMessage);
    header.totalLength += static_cast<unsigned int>(body.size());
    const char*   headCharBuf = reinterpret_cast<const char*>(&header);
    char_buffer_t message;
    std::copy(headCharBuf, headCharBuf + sizeof(header), std::back_inserter(message));
    std::copy(body.begin(), body.end(), std::back_inserter(message));
    return message;
}

class LargeMessageReceiver
{
public:
    static size_t CheckBytesLeftToRead(char_buf_cspan_t message)
    {
        CheckMessage(message);

        const MyHeader* pHeader = reinterpret_cast<const MyHeader*>(&message.front());

        if (std::string(pHeader->magicString) != "MyHeader")
        {
            throw std::runtime_error("cannot find magic string");
        }

        if (pHeader->totalLength < message.size())
        {
            throw std::length_error("invalid total length in header");
        }

        return pHeader->totalLength - message.size();
    }

    void MessageReceivedHandler(char_buf_cspan_t message)
    {
        CheckMessage(message);

        {
            char_buffer_t body(message.begin() + sizeof(MyHeader), message.end());
            m_myMessage = DeserializeMessage<MyLargeMessage>(body, eArchiveType::portableBinary);

            std::lock_guard<std::mutex> lock(m_mutex);
            ++m_messageCounter;
        }

        m_messageEvent.Signal();
    }

    bool WaitForMessage(const size_t milliseconds)
    {
        return m_messageEvent.WaitForTime(static_cast<unsigned int>(milliseconds));
    }

    const MyLargeMessage& Message() const
    {
        return m_myMessage;
    }

    size_t MessageCount() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_messageCounter;
    }

private:
    mutable std::mutex m_mutex;
    SyncEvent          m_messageEvent;
    MyLargeMessage     m_myMessage;
    size_t             m_messageCounter{0};

    static void CheckMessage(char_buf_cspan_t message)
    {
        if (message.size() < sizeof(MyHeader))
        {
            throw std::length_error("message buffer contains too few bytes");
        }
    }
};

template <typename T, typename A> class TMessageDispatcher
{
public:
    TMessageDispatcher() = default;

    void DispatchMessage(default_received_message_ptr_t message)
    {
        int command = message->header.messageId;

        if (command == 666)
        {
            m_header = message->header;

            if (!message->body.empty())
            {
                m_myMessage = ToObject<T, A>(message->body);
            }
        }

        m_messageEvent.Signal();
    }

    bool WaitForMessage(const unsigned int milliseconds)
    {
        return m_messageEvent.WaitForTime(milliseconds);
    }

    const MessageHeader& Header() const
    {
        return m_header;
    }

    const T& Message() const
    {
        return m_myMessage;
    }

private:
    SyncEvent    m_messageEvent;
    MessageHeader m_header;
    T           m_myMessage;
};

typedef TMessageDispatcher<MyMessage, core_lib::serialize::archives::in_port_bin_t> MessageDispatcher;

#pragma pack(push, 1)
struct MyPodMessage
{
    int    value;
    char   szString[8];
    double dValues[100];
};
#pragma pack(pop)

MyPodMessage PodMessageFactory()
{
    MyPodMessage message;

    message.value = 666;
    strcpy(message.szString, "666");
    std::fill(message.dValues, message.dValues + 100, 666.0);

    return message;
}

typedef TMessageDispatcher<MyPodMessage, core_lib::serialize::archives::in_raw_t> PodMessageDispatcher;

TEST(AsioTest, testCase_SerializationLibUsed)
{
#if defined(USE_BOOST_SERIALIZATION)
    GOUT("*** USING BOOST SERIALIZATION ***");
#else
    GOUT("*** USING CEREAL ***");
#endif
}

// ****************************************************************************
// Asio tests
// ****************************************************************************
TEST(AsioTest, testCase_TestAsync)
{
    char_buffer_t   message = BuildMessage();
    MessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer server(
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &svrReceiver, std::placeholders::_1),
		settings);

    MessageReceiver cltReceiver;
    TcpClient       client(
        std::make_pair(ADDRESS_ONE, 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
		settings);

    client.SendMessageToServerAsync(message);

    svrReceiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    server.SendMessageToClientAsync(clientConn, message);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestSync)
{
    char_buffer_t   message = BuildMessage();
    MessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer server(
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &svrReceiver, std::placeholders::_1),
		settings);

    MessageReceiver cltReceiver;
    TcpClient       client(
        std::make_pair(ADDRESS_ONE, 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
		settings);

    EXPECT_TRUE(client.SendMessageToServerSync(message) == true);

    svrReceiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    EXPECT_TRUE(server.SendMessageToClientSync(clientConn, message) == true);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestKeepAlive)
{
    char_buffer_t   message = BuildMessage();
    MessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings connSettings(sizeof(MyHeader),
                                                 core_lib::asio::tcp::eSendOption::nagleOff,
                                                 core_lib::asio::tcp::MAX_UNSENT_ASYNC_MSG_COUNT,
                                                 0,
                                                 core_lib::asio::tcp::MAX_TCP_CONNECT_TIMEOUT,
                                                 1024 * 1024,
                                                 1024 * 1024,
                                                 core_lib::asio::tcp::eKeepAliveOption::on);

    TcpServer server(
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &svrReceiver, std::placeholders::_1),
        connSettings);

    MessageReceiver cltReceiver;
    TcpClient       client(
        std::make_pair(ADDRESS_ONE, 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
        connSettings);

    EXPECT_TRUE(client.SendMessageToServerSync(message) == true);

    svrReceiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    EXPECT_TRUE(server.SendMessageToClientSync(clientConn, message) == true);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestSync_LargeMessage)
{
    char_buffer_t        message = BuildLargeMessage();
    LargeMessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer server(22222,
				 std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
				 std::bind(&LargeMessageReceiver::MessageReceivedHandler,
						   &svrReceiver,
						   std::placeholders::_1),
				 settings);

    LargeMessageReceiver cltReceiver;
    TcpClient client(std::make_pair(ADDRESS_ONE, 22222),
				 std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
				 std::bind(&LargeMessageReceiver::MessageReceivedHandler,
						   &cltReceiver,
						   std::placeholders::_1),
				 settings);

    EXPECT_TRUE(client.SendMessageToServerSync(message) == true);

    svrReceiver.WaitForMessage(3000);
    MyLargeMessage expectedMessage;
    expectedMessage.FillMessage();
    MyLargeMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    EXPECT_TRUE(server.SendMessageToClientSync(clientConn, message) == true);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestAsync_LargeMessage)
{
    char_buffer_t        message = BuildLargeMessage();
    LargeMessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer server(22222,
				 std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
				 std::bind(&LargeMessageReceiver::MessageReceivedHandler,
						   &svrReceiver,
						   std::placeholders::_1),
				 settings);

    LargeMessageReceiver cltReceiver;
    TcpClient client(std::make_pair(ADDRESS_ONE, 22222),
				 std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
				 std::bind(&LargeMessageReceiver::MessageReceivedHandler,
						   &cltReceiver,
						   std::placeholders::_1),
				 settings);

    EXPECT_TRUE(client.SendMessageToServerAsync(message) == true);

    svrReceiver.WaitForMessage(3000);
    MyLargeMessage expectedMessage;
    expectedMessage.FillMessage();
    MyLargeMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    EXPECT_TRUE(server.SendMessageToClientAsync(clientConn, message) == true);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestSync_LargeMessage_2)
{
    char_buffer_t        message = BuildLargeMessage(625000);
    LargeMessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer server(22222,
                     std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
                     std::bind(&LargeMessageReceiver::MessageReceivedHandler,
                               &svrReceiver,
                               std::placeholders::_1),
					 settings);

    LargeMessageReceiver cltReceiver;
    TcpClient client(std::make_pair(ADDRESS_ONE, 22222),
                     std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
                     std::bind(&LargeMessageReceiver::MessageReceivedHandler,
                               &cltReceiver,
                               std::placeholders::_1),
					 settings);

    MyLargeMessage expectedMessage;
    expectedMessage.FillMessage(625000);

    for (size_t i = 0; i < 100; ++i)
    {
        EXPECT_TRUE(client.SendMessageToServerSync(message) == true);

        svrReceiver.WaitForMessage(3000);

        MyLargeMessage receivedMessage = svrReceiver.Message();
        EXPECT_TRUE(receivedMessage == expectedMessage);

        auto clientConn = client.GetClientDetailsForServer();
        EXPECT_TRUE(server.SendMessageToClientSync(clientConn, message) == true);

        cltReceiver.WaitForMessage(3000);
        receivedMessage = cltReceiver.Message();
        EXPECT_TRUE(receivedMessage == expectedMessage);
    }
}

TEST(AsioTest, testCase_TestAsync_LargeMessage_2)
{
    char_buffer_t        message = BuildLargeMessage(625000);
    LargeMessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer server(22222,
				 std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
				 std::bind(&LargeMessageReceiver::MessageReceivedHandler,
						   &svrReceiver,
						   std::placeholders::_1),
				 settings);

    LargeMessageReceiver cltReceiver;
    TcpClient client(std::make_pair(ADDRESS_ONE, 22222),
				 std::bind(&LargeMessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
				 std::bind(&LargeMessageReceiver::MessageReceivedHandler,
						   &cltReceiver,
						   std::placeholders::_1),
				 settings);

    MyLargeMessage expectedMessage;
    expectedMessage.FillMessage(625000);

    for (size_t i = 0; i < 100; ++i)
    {
        EXPECT_TRUE(client.SendMessageToServerAsync(message) == true);

        svrReceiver.WaitForMessage(3000);

        MyLargeMessage receivedMessage = svrReceiver.Message();
        EXPECT_TRUE(receivedMessage == expectedMessage);

        auto clientConn = client.GetClientDetailsForServer();
        EXPECT_TRUE(server.SendMessageToClientAsync(clientConn, message) == true);

        cltReceiver.WaitForMessage(3000);
        receivedMessage = cltReceiver.Message();
        EXPECT_TRUE(receivedMessage == expectedMessage);
    }
}

TEST(AsioTest, testCase_TestBadConnect_InvalidTarget)
{
    char_buffer_t message = BuildMessage();
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    MessageReceiver cltReceiver;
    TcpClient       client(
        std::make_pair("191.169.0.1", 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
		settings);

    EXPECT_FALSE(client.Connected());
}

TEST(AsioTest, testCase_TestBadConnect_LateTarget)
{
    char_buffer_t message = BuildMessage();

    MessageReceiver cltReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpClient       client(
        std::make_pair(ADDRESS_ONE, 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
	    settings);

    EXPECT_FALSE(client.Connected());

    MessageReceiver svrReceiver;
    TcpServer       server(
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &svrReceiver, std::placeholders::_1),
	    settings);

    EXPECT_TRUE(client.SendMessageToServerSync(message) == true);

    svrReceiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    EXPECT_TRUE(server.SendMessageToClientSync(clientConn, message) == true);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestAsync_ExternalIoService)
{
    IoContextThreadGroup ioThreadGroup;

    char_buffer_t   message = BuildMessage();
    MessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer       server(
        ioThreadGroup.IoService(),
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &svrReceiver, std::placeholders::_1),
	    settings);

    MessageReceiver cltReceiver;
    TcpClient       client(
        ioThreadGroup.IoService(),
        std::make_pair(ADDRESS_ONE, 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
	    settings);

    client.SendMessageToServerAsync(message);

    svrReceiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    server.SendMessageToClientAsync(clientConn, message);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestSync_ExternalIoService)
{
    IoContextThreadGroup ioThreadGroup;

    char_buffer_t   message = BuildMessage();
    MessageReceiver svrReceiver;
	core_lib::asio::tcp::TcpConnSettings settings;
	settings.minAmountToRead = sizeof(MyHeader);

    TcpServer       server(
        ioThreadGroup.IoService(),
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &svrReceiver, std::placeholders::_1),
		settings);

    MessageReceiver cltReceiver;
    TcpClient       client(
        ioThreadGroup.IoService(),
        std::make_pair(ADDRESS_ONE, 22222),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &cltReceiver, std::placeholders::_1),
		settings);

    EXPECT_TRUE(client.SendMessageToServerSync(message) == true);

    svrReceiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = svrReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);

    auto clientConn = client.GetClientDetailsForServer();
    EXPECT_TRUE(server.SendMessageToClientSync(clientConn, message) == true);

    cltReceiver.WaitForMessage(3000);
    receivedMessage = cltReceiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestTypedAsync)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;

    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    MessageHandler    cltMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client(
        serverConn,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &cltMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler, std::placeholders::_1),
        messageBuilder);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    client.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    server.SendMessageToClientAsync(messageToSend, respAddress, 666);
    clientDispatcher.WaitForMessage(3000);

    receivedMessage = clientDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestTypedSync)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    MessageHandler    cltMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client(
        serverConn,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &cltMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler, std::placeholders::_1),
        messageBuilder);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(client.SendMessageToServerSync(messageToSend, 666) == true);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    EXPECT_TRUE(server.SendMessageToClientSync(messageToSend, respAddress, 666) == true);
    clientDispatcher.WaitForMessage(3000);

    receivedMessage = clientDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestTyped_SendToAll_1)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    MessageHandler    cltMessageHandler1(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client1(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler1, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler1, std::placeholders::_1),
        messageBuilder);

    MessageDispatcher clientDispatcher2;
    MessageHandler    cltMessageHandler2(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client2(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler2, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler2, std::placeholders::_1),
        messageBuilder);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    client1.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    client2.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    server.SendMessageToAllClients(messageToSend, 666);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    receivedMessage = clientDispatcher1.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);

    receivedMessage = clientDispatcher2.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestTyped_SendToAll_2)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    MessageHandler    cltMessageHandler1(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client1(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler1, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler1, std::placeholders::_1),
        messageBuilder);

    MessageDispatcher clientDispatcher2;
    MessageHandler    cltMessageHandler2(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client2(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler2, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler2, std::placeholders::_1),
        messageBuilder);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    client1.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    client2.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    server.SendMessageToAllClients(messageToSend, 666, serverConn);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    receivedMessage = clientDispatcher1.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);

    receivedMessage = clientDispatcher2.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestTypedAsync_Hdr)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    MessageHandler    cltMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client(
        serverConn,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &cltMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler, std::placeholders::_1),
        messageBuilder);

    client.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    server.SendMessageToClientAsync(respAddress, 666);
    clientDispatcher.WaitForMessage(3000);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestTypedSync_Hdr)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    MessageHandler    cltMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client(
        serverConn,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &cltMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler, std::placeholders::_1),
        messageBuilder);

    EXPECT_TRUE(client.SendMessageToServerSync(666) == true);
    serverDispatcher.WaitForMessage(3000);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    EXPECT_TRUE(server.SendMessageToClientSync(respAddress, 666) == true);
    clientDispatcher.WaitForMessage(3000);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestTyped_SendToAll_1_Hdr)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    MessageHandler    cltMessageHandler1(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client1(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler1, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler1, std::placeholders::_1),
        messageBuilder);

    MessageDispatcher clientDispatcher2;
    MessageHandler    cltMessageHandler2(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client2(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler2, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler2, std::placeholders::_1),
        messageBuilder);

    client1.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    client2.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    server.SendMessageToAllClients(666);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestTyped_SendToAll_2_Hdr)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher serverDispatcher;
    MessageHandler    svrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedServer<MessageBuilder> server(
        22222,
        std::bind(&MessageHandler::CheckBytesLeftToRead, &svrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &svrMessageHandler, std::placeholders::_1),
        messageBuilder);

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    MessageHandler    cltMessageHandler1(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client1(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler1, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler1, std::placeholders::_1),
        messageBuilder);

    MessageDispatcher clientDispatcher2;
    MessageHandler    cltMessageHandler2(
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    TcpTypedClient<MessageBuilder> client2(
        serverConn,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &cltMessageHandler2, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &cltMessageHandler2, std::placeholders::_1),
        messageBuilder);

    client1.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    client2.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    server.SendMessageToAllClients(666, serverConn);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

//*************

TEST(AsioTest, testCase_TestSimpleAsync)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    MyMessage messageToSend;
    messageToSend.FillMessage();

    client.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    server.SendMessageToClientAsync(messageToSend, respAddress, 666);
    clientDispatcher.WaitForMessage(3000);

    receivedMessage = clientDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestSimpleSync)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(client.SendMessageToServerSync(messageToSend, 666) == true);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    EXPECT_TRUE(server.SendMessageToClientSync(messageToSend, respAddress, 666) == true);
    clientDispatcher.WaitForMessage(3000);

    receivedMessage = clientDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestSimpleSync_AltSettings)
{
    SimpleTcpSettings settings;
    settings.connSettings.recvBufferSize         = 8 * 1024 * 1024;
    settings.connSettings.maxMessageSize         = 1024 * 1024;
    settings.connSettings.recvMessageReserveSize = 1024 * 1024;
    settings.connSettings.maxReadChunkSize       = 0;

    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1),
        settings);

    connection_t      serverConn = std::make_pair("127.0.0.1", 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1),
        settings);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(client.SendMessageToServerSync(666, messageToSend) == true);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.ReturnAddress, static_cast<uint16_t>(std::stoi(header.ReturnPort)));
    EXPECT_TRUE(server.SendMessageToClientSync(respAddress, 666, messageToSend) == true);
    clientDispatcher.WaitForMessage(3000);

    receivedMessage = clientDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.ReturnAddress, static_cast<uint16_t>(std::stoi(header.ReturnPort)));

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestSimpleSync_OnCloseCallback)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    server.SetOnCloseCallback(
        [](connection_t const& clientConn)
        {
            GOUT("*** OnClose Callback ***");
            EXPECT_EQ(clientConn.first, ADDRESS_ONE);
        });

    // Reduce scope of client
    {
        connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
        MessageDispatcher clientDispatcher;
        SimpleTcpClient   client(serverConn,
                               std::bind(&MessageDispatcher::DispatchMessage,
                                         &clientDispatcher,
                                         std::placeholders::_1));

        MyMessage messageToSend;
        messageToSend.FillMessage();

        EXPECT_TRUE(client.SendMessageToServerSync(messageToSend, 666) == true);
        serverDispatcher.WaitForMessage(3000);

        MyMessage receivedMessage = serverDispatcher.Message();
        EXPECT_TRUE(receivedMessage == messageToSend);

        MessageHeader  header      = serverDispatcher.Header();
        connection_t respAddress = std::make_pair(
            header.responseAddress, header.responsePort);
        EXPECT_TRUE(server.SendMessageToClientSync(messageToSend, respAddress, 666) == true);
        clientDispatcher.WaitForMessage(3000);

        receivedMessage = clientDispatcher.Message();
        EXPECT_TRUE(receivedMessage == messageToSend);

        header      = clientDispatcher.Header();
        respAddress = std::make_pair(header.responseAddress,
                                     header.responsePort);

        EXPECT_TRUE(respAddress == serverConn);
    }

    SyncEvent pause;
    pause.WaitForTime(1000);
}

TEST(AsioTest, testCase_TestSimpleAsync_Large)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    MyMessage messageToSend;
    messageToSend.FillMessage(625000);

    for (size_t i = 0; i < 100; ++i)
    {
        client.SendMessageToServerAsync(messageToSend, 666);
        serverDispatcher.WaitForMessage(3000);

        MyMessage receivedMessage = serverDispatcher.Message();
        EXPECT_TRUE(receivedMessage == messageToSend);

        MessageHeader  header      = serverDispatcher.Header();
        connection_t respAddress = std::make_pair(
            header.responseAddress, header.responsePort);
        server.SendMessageToClientAsync(messageToSend, respAddress, 666);
        clientDispatcher.WaitForMessage(3000);

        receivedMessage = clientDispatcher.Message();
        EXPECT_TRUE(receivedMessage == messageToSend);

        header      = clientDispatcher.Header();
        respAddress = std::make_pair(header.responseAddress,
                                     header.responsePort);

        EXPECT_TRUE(respAddress == serverConn);
    }
}

TEST(AsioTest, testCase_TestSimpleSync_Large)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    MyMessage messageToSend;
    messageToSend.FillMessage(625000);

    for (size_t i = 0; i < 100; ++i)
    {
        EXPECT_TRUE(client.SendMessageToServerSync(messageToSend, 666) == true);
        serverDispatcher.WaitForMessage(3000);

        MyMessage receivedMessage = serverDispatcher.Message();
        EXPECT_TRUE(receivedMessage == messageToSend);

        MessageHeader  header      = serverDispatcher.Header();
        connection_t respAddress = std::make_pair(
            header.responseAddress, header.responsePort);
        EXPECT_TRUE(server.SendMessageToClientSync(messageToSend, respAddress, 666) == true);
        clientDispatcher.WaitForMessage(3000);

        receivedMessage = clientDispatcher.Message();
        EXPECT_TRUE(receivedMessage == messageToSend);

        header      = clientDispatcher.Header();
        respAddress = std::make_pair(header.responseAddress,
                                     header.responsePort);

        EXPECT_TRUE(respAddress == serverConn);
    }
}

TEST(AsioTest, testCase_TestSimple_SendToAll_1)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    SimpleTcpClient   client1(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1));

    MessageDispatcher clientDispatcher2;
    SimpleTcpClient   client2(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1));

    MyMessage messageToSend;
    messageToSend.FillMessage();

    client1.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    client2.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    server.SendMessageToAllClients(messageToSend, 666);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    receivedMessage = clientDispatcher1.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);

    receivedMessage = clientDispatcher2.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestSimple_SendToAll_2)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    SimpleTcpClient   client1(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1));

    MessageDispatcher clientDispatcher2;
    SimpleTcpClient   client2(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1));

    MyMessage messageToSend;
    messageToSend.FillMessage();

    client1.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    client2.SendMessageToServerAsync(messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    server.SendMessageToAllClients(messageToSend, 666, serverConn);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    receivedMessage = clientDispatcher1.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);

    receivedMessage = clientDispatcher2.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestSimpleAsync_Hdr)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    client.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    server.SendMessageToClientAsync(respAddress, 666);
    clientDispatcher.WaitForMessage(3000);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestSimpleSync_Hdr)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t      serverConn = std::make_pair(ADDRESS_ONE, 22222);
    MessageDispatcher clientDispatcher;
    SimpleTcpClient   client(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    EXPECT_TRUE(client.SendMessageToServerSync(666) == true);
    serverDispatcher.WaitForMessage(3000);

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    EXPECT_TRUE(server.SendMessageToClientSync(respAddress, 666) == true);
    clientDispatcher.WaitForMessage(3000);

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestSimple_SendToAll_1_Hdr)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    SimpleTcpClient   client1(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1));

    MessageDispatcher clientDispatcher2;
    SimpleTcpClient   client2(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1));

    client1.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    client2.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    server.SendMessageToAllClients(666);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == "0.0.0.0");
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestSimple_SendToAll_2_Hdr)
{
    MessageDispatcher serverDispatcher;
    SimpleTcpServer   server(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t serverConn = std::make_pair(ADDRESS_ONE, 22222);

    MessageDispatcher clientDispatcher1;
    SimpleTcpClient   client1(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher1, std::placeholders::_1));

    MessageDispatcher clientDispatcher2;
    SimpleTcpClient   client2(
        serverConn,
        std::bind(&MessageDispatcher::DispatchMessage, &clientDispatcher2, std::placeholders::_1));

    client1.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    client2.SendMessageToServerAsync(666);
    serverDispatcher.WaitForMessage(3000);

    server.SendMessageToAllClients(666, serverConn);
    clientDispatcher1.WaitForMessage(3000);
    clientDispatcher2.WaitForMessage(3000);

    MessageHeader header = clientDispatcher1.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);

    header = clientDispatcher2.Header();
    EXPECT_TRUE(std::string(header.responseAddress) == serverConn.first);
    EXPECT_TRUE(header.responsePort == serverConn.second);
}

TEST(AsioTest, testCase_TestUdpBroadcast)
{
    char_buffer_t   message = BuildMessage();
    MessageReceiver receiver;
    UdpReceiver     udpReceiver(
        22222,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1));
    UdpSender udpSender(std::make_pair("255.255.255.255", 22222));

    EXPECT_TRUE(udpSender.SendMsg(message) == true);

    receiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = receiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestUdpUnicast1)
{
    char_buffer_t   message = BuildMessage();
    MessageReceiver receiver;
    UdpReceiver     udpReceiver(
        22223,
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1),
        eUdpOption::unicast);

    UdpSender udpSender(std::make_pair(ADDRESS_ONE, 22223), eUdpOption::unicast);

    EXPECT_TRUE(udpSender.SendMsg(message) == true);

    receiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = receiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestUdpUnicast2)
{
    char_buffer_t message = BuildMessage();

    UdpSender udpSender(std::make_pair(ADDRESS_ONE, 26262), eUdpOption::unicast);

    EXPECT_TRUE(udpSender.SendMsg(message));
}

TEST(AsioTest, testCase_TestUdpUnicast_ExternalIOService_StopAndCloseDelay)
{
    char_buffer_t message = BuildMessage();

    GOUT("Starting UdpReceiver external IO close socket tests (with stop and delay)...may take 60s "
         "or more.");

    for (size_t i = 0; i < 60; ++i)
    {
        UdpSender udpSender(std::make_pair(ADDRESS_ONE, 22223), eUdpOption::unicast);
        size_t    numSent = 0;

        auto sendTick = [&]()
        {
            if (udpSender.SendMsg(message))
            {
                ++numSent;
            }
        };

        MessageReceiver              receiver;
        IoContextThreadGroup         ioThreadGroup(1);
        SyncEvent                    recvEvent;
        std::unique_ptr<UdpReceiver> udpReceiver = std::make_unique<UdpReceiver>(
            ioThreadGroup.IoService(),
            22223,
            std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
            std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1),
            eUdpOption::unicast);

        EventThread evt(sendTick, 100, false);

        recvEvent.WaitForTime(1050);
        auto count = receiver.MessageCount();

        EXPECT_TRUE(count >= 10);

        ioThreadGroup.IoService().stop();
        recvEvent.WaitForTime(250);
    }
}

TEST(AsioTest, testCase_TestUdpUnicast_ExternalIOService_NoCloseDelayOrStop)
{
    char_buffer_t message = BuildMessage();

    GOUT("Starting UdpReceiver external IO close socket tests (no stop, no delay)...may take 60s "
         "or more.");

    for (size_t i = 0; i < 60; ++i)
    {
        UdpSender udpSender(std::make_pair(ADDRESS_ONE, 22223), eUdpOption::unicast);
        size_t    numSent = 0;

        auto sendTick = [&]()
        {
            if (udpSender.SendMsg(message))
            {
                ++numSent;
            }
        };

        MessageReceiver              receiver;
        IoContextThreadGroup         ioThreadGroup(1);
        SyncEvent                    recvEvent;
        std::unique_ptr<UdpReceiver> udpReceiver = std::make_unique<UdpReceiver>(
            ioThreadGroup.IoService(),
            22223,
            std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
            std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1),
            eUdpOption::unicast);

        EventThread evt(sendTick, 100, false);

        recvEvent.WaitForTime(1050);
        auto count = receiver.MessageCount();

        EXPECT_TRUE(count >= 10);
    }
}

TEST(AsioTest, testCase_TestUdpUnicast_ExternalSharedIOService_NoCloseDelayOrStop)
{
    char_buffer_t message = BuildMessage();

    GOUT("Starting UdpReceiver external shared IO close socket tests (no stop, no delay)...may "
         "take 60s "
         "or more.");

    for (size_t i = 0; i < 60; ++i)
    {
        IoContextThreadGroup ioThreadGroup(1);

        UdpSender udpSender(
            ioThreadGroup.IoService(), std::make_pair(ADDRESS_ONE, 22223), eUdpOption::unicast);
        size_t numSent = 0;

        auto sendTick = [&]()
        {
            if (udpSender.SendMsg(message))
            {
                ++numSent;
            }
        };

        MessageReceiver              receiver;
        SyncEvent                    recvEvent;
        std::unique_ptr<UdpReceiver> udpReceiver = std::make_unique<UdpReceiver>(
            ioThreadGroup.IoService(),
            22223,
            std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
            std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1),
            eUdpOption::unicast);

        EventThread evt(sendTick, 100, false);

        recvEvent.WaitForTime(1050);
        auto count = receiver.MessageCount();

        EXPECT_TRUE(count >= 10);
    }
}

TEST(AsioTest, testCase_TestTypedUdpBroadcast)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher rcvrDispatcher;
    MessageHandler    rcvrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    UdpReceiver udpReceiver(
        22222,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &rcvrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &rcvrMessageHandler, std::placeholders::_1));

    UdpTypedSender<MessageBuilder> udpSender(std::make_pair("255.255.255.255", 22222),
                                             messageBuilder);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(udpSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestTypedUdpUnicast)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher rcvrDispatcher;
    MessageHandler    rcvrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    UdpReceiver udpReceiver(
        22227,
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &rcvrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &rcvrMessageHandler, std::placeholders::_1),
        eUdpOption::unicast);

    UdpTypedSender<MessageBuilder> udpSender(
        std::make_pair(ADDRESS_ONE, 22227), messageBuilder, eUdpOption::unicast);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(udpSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestSimpleUdpBroadcast)
{
    MessageDispatcher rcvrDispatcher;
    SimpleUdpReceiver udpReceiver(
        22222,
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1));

    SimpleUdpSender udpSender(std::make_pair("255.255.255.255", 22222));

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(udpSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestSimpleUdpUnicast)
{
    MessageDispatcher rcvrDispatcher;
    SimpleUdpReceiver udpReceiver(
        22223,
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        eUdpOption::unicast);

    SimpleUdpSender udpSender(std::make_pair(ADDRESS_ONE, 22223), eUdpOption::unicast);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(udpSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestSerializePOD)
{
    PodMessageDispatcher serverDispatcher;
    SimpleTcpServer      server(
        22222,
        std::bind(&PodMessageDispatcher::DispatchMessage, &serverDispatcher, std::placeholders::_1));

    connection_t         serverConn = std::make_pair(ADDRESS_ONE, 22222);
    PodMessageDispatcher clientDispatcher;
    SimpleTcpClient      client(
        serverConn,
        std::bind(&PodMessageDispatcher::DispatchMessage, &clientDispatcher, std::placeholders::_1));

    MyPodMessage messageToSend = PodMessageFactory();
    client.SendMessageToServerAsync<MyPodMessage, core_lib::serialize::archives::out_raw_t>(
        messageToSend, 666);
    serverDispatcher.WaitForMessage(3000);

    MyPodMessage receivedMessage = serverDispatcher.Message();
    EXPECT_TRUE(receivedMessage.value == messageToSend.value);
    EXPECT_TRUE(std::string(receivedMessage.szString) == std::string(receivedMessage.szString));

    MessageHeader  header = serverDispatcher.Header();
    connection_t respAddress =
        std::make_pair(header.responseAddress, header.responsePort);
    server.SendMessageToClientAsync<MyPodMessage, core_lib::serialize::archives::out_raw_t>(
        messageToSend, respAddress, 666);
    clientDispatcher.WaitForMessage(3000);

    receivedMessage = clientDispatcher.Message();
    EXPECT_TRUE(receivedMessage.value == messageToSend.value);
    EXPECT_TRUE(std::string(receivedMessage.szString) == std::string(receivedMessage.szString));

    header = clientDispatcher.Header();
    respAddress =
        std::make_pair(header.responseAddress, header.responsePort);

    EXPECT_TRUE(respAddress == serverConn);
}

TEST(AsioTest, testCase_TestMulticast_DefaultAdapter)
{
    char_buffer_t   message = BuildMessage();
    MessageReceiver receiver;

    MulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1));

    MulticastSender mcSender(std::make_pair("239.254.0.1", 19191));

    EXPECT_TRUE(mcSender.SendMsg(message) == true);

    receiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = receiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestTypedMulticast_DefaultAdapter)
{
    MessageBuilder    messageBuilder;
    MessageDispatcher rcvrDispatcher;
    MessageHandler    rcvrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    MulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &rcvrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &rcvrMessageHandler, std::placeholders::_1));

    MulticastTypedSender<MessageBuilder> mcSender(std::make_pair("239.254.0.1", 19191),
                                                  messageBuilder);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(mcSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestSimpleMulticast_DefaultAdapter)
{
    MessageDispatcher       rcvrDispatcher;
    SimpleMulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1));

    SimpleMulticastSender mcSender(std::make_pair("239.254.0.1", 19191));

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(mcSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestMulticast_SpecificAdapter)
{
    // This test requires a "loopback" test adapter to exist
    // with settings 160.51.100.100/255.255.0.0.
    char_buffer_t   message = BuildMessage();
    MessageReceiver receiver;

    MulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(&MessageReceiver::CheckBytesLeftToRead, std::placeholders::_1),
        std::bind(&MessageReceiver::MessageReceivedHandler, &receiver, std::placeholders::_1),
        ADDRESS_ONE);

    MulticastSender mcSender(std::make_pair("239.254.0.1", 19191), ADDRESS_ONE);

    EXPECT_TRUE(mcSender.SendMsg(message) == true);

    receiver.WaitForMessage(3000);
    MyMessage expectedMessage;
    expectedMessage.FillMessage();
    MyMessage receivedMessage = receiver.Message();
    EXPECT_TRUE(receivedMessage == expectedMessage);
}

TEST(AsioTest, testCase_TestTypedMulticast_SpecificAdapter)
{
    // This test requires a "loopback" test adapter to exist
    // with settings 160.51.100.100/255.255.0.0.
    MessageBuilder    messageBuilder;
    MessageDispatcher rcvrDispatcher;
    MessageHandler    rcvrMessageHandler(
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        DEFAULT_MAGIC_STRING);
    MulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(
            &MessageHandler::CheckBytesLeftToRead, &rcvrMessageHandler, std::placeholders::_1),
        std::bind(
            &MessageHandler::MessageReceivedHandler, &rcvrMessageHandler, std::placeholders::_1),
        ADDRESS_ONE);

    MulticastTypedSender<MessageBuilder> mcSender(
        std::make_pair("239.254.0.1", 19191), messageBuilder, ADDRESS_ONE);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(mcSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestSimpleMulticast_SpecificAdapter)
{
    // This test requires a "loopback" test adapter to exist
    // with settings 160.51.100.100/255.255.0.0.
    MessageDispatcher       rcvrDispatcher;
    SimpleMulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        ADDRESS_ONE);

    SimpleMulticastSender mcSender(std::make_pair("239.254.0.1", 19191), ADDRESS_ONE);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(mcSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_TRUE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestSimpleMulticast_DifferentAdapters)
{
    // This test requires a "loopback" test adapter to exist
    // with settings 160.51.100.100/255.255.0.0 and another
    // adapter on IP address 10.192.44.1/255.255.0.0.
    MessageDispatcher       rcvrDispatcher;
    SimpleMulticastReceiver mcReceiver(
        std::make_pair("239.254.0.1", 19191),
        std::bind(&MessageDispatcher::DispatchMessage, &rcvrDispatcher, std::placeholders::_1),
        ADDRESS_ONE);

    SimpleMulticastSender mcSender(std::make_pair("239.254.0.1", 19191), ADDRESS_TWO);

    MyMessage messageToSend;
    messageToSend.FillMessage();

    EXPECT_TRUE(mcSender.SendMsg(messageToSend, 666) == true);

    rcvrDispatcher.WaitForMessage(3000);

    MyMessage receivedMessage = rcvrDispatcher.Message();
    EXPECT_FALSE(receivedMessage == messageToSend);
}

TEST(AsioTest, testCase_TestAsync_SmallSendPool)
{
    hgl::asio_compat::io_service_t io;
    auto                           connections = std::make_shared<TcpConnections>();

    TcpConnSettings settings;
    settings.sendPoolMsgSize               = 64;
    settings.sendPoolMsgCount              = 1;
    settings.maxAllowedUnsentAsyncMessages = 3;

    auto connection = std::make_shared<TcpConnection>(
        io,
        connections,
        [](char_buf_cspan_t) { return size_t{0}; },
        [](char_buf_cspan_t) {},
        settings);

    boost_tcp_acceptor_t acceptor(io, boost_tcp_t::endpoint(boost_tcp_t::v4(), 0));
    auto                 endpoint = acceptor.local_endpoint();
    endpoint.address(
        boost_tcp_t::endpoint(hgl::asio_compat::make_address("127.0.0.1"), 0).address());

    connection->Socket().connect(endpoint);
    boost_tcp_t::socket peer{io};
    acceptor.accept(peer);

    const char             data[] = {'A'};
    const char_buf_cspan_t message{data, sizeof(data)};

    // The executor is idle, so none of these reservations can be retired yet.
    EXPECT_TRUE(connection->SendMessageAsync(message));
    EXPECT_TRUE(connection->SendMessageAsync(message));
    EXPECT_TRUE(connection->SendMessageAsync(message));
    EXPECT_FALSE(connection->SendMessageAsync(message));
    EXPECT_EQ(3u, connection->NumberOfUnsentAsyncMessages());

    io.run();
    EXPECT_EQ(0u, connection->NumberOfUnsentAsyncMessages());

#if BOOST_VERSION >= 106600
    io.restart();
#else
    io.reset();
#endif

    EXPECT_TRUE(connection->SendMessageAsync(message));
    io.run();
    EXPECT_EQ(0u, connection->NumberOfUnsentAsyncMessages());
}

TEST(AsioTest, testCase_TestAsyncClose_RemovesConnectionOnce)
{
    hgl::asio_compat::io_service_t io;
    auto                           connections = std::make_shared<TcpConnections>();
    const connection_t             endpoint{"127.0.0.1", 22222};
    size_t                         closeCount = 0;

    connections->SetOnCloseCallback(
        [&](connection_t const& closedEndpoint)
        {
            EXPECT_EQ(endpoint, closedEndpoint);
            ++closeCount;
        });

    auto connection = std::make_shared<TcpConnection>(
        io,
        connections,
        [](char_buf_cspan_t) { return size_t{0}; },
        [](char_buf_cspan_t) {},
        TcpConnSettings{});

    connections->Add(endpoint, connection);
    connection->CloseConnectionAsync();
    connection->CloseConnectionAsync();

    EXPECT_EQ(0u, closeCount);
    EXPECT_FALSE(connections->Empty());

    io.run();

    EXPECT_TRUE(connections->Empty());
    EXPECT_EQ(1u, closeCount);
    EXPECT_NO_THROW(connection->CloseConnection());
    EXPECT_EQ(1u, closeCount);
}

TEST(AsioTest, testCase_TestBuildMessageInto_MatchesBuild)
{
    MessageBuilder         builder;
    const connection_t     replyAddress{"127.0.0.1", 12345};
    const char_buffer_t    raw{'A', '\0', 'B'};
    const char_buf_cspan_t payload{raw.data(), raw.size()};

    // An unspecified response address uses the fallback.
    const auto    rawFrame = builder.Build(payload, 666, 42, 7, replyAddress);
    char_buffer_t destination(rawFrame.size());

    ASSERT_TRUE(BuildMessageInto(char_buf_span_t{destination.data(), destination.size()},
                                 payload,
                                 666,
                                 42,
                                 7,
                                 NULL_CONNECTION,
                                 replyAddress,
                                 builder));

    EXPECT_EQ(char_buffer_t(rawFrame.begin(), rawFrame.end()), destination);

    MyMessage message;
    message.FillMessage();

    using Archive = serialize::archives::out_port_bin_t;
    const auto serialisedFrame =
        builder.Build<MyMessage, Archive>(666, message, 42, 7, replyAddress);
    const char_buffer_t expected(serialisedFrame.begin(), serialisedFrame.end());

    // An explicit response address takes precedence over the fallback.
    const connection_t otherAddress{"127.0.0.1", 54321};
    const bool         built =
        BuildMessageInto<MyMessage, Archive>(666,
                                             message,
                                             42,
                                             7,
                                             replyAddress,
                                             otherAddress,
                                             builder,
                                             [&](size_t wireBytes) -> char_buf_span_t
                                             {
                                                 EXPECT_EQ(expected.size(), wireBytes);
                                                 destination.resize(wireBytes);
                                                 return {destination.data(), destination.size()};
                                             });

    ASSERT_TRUE(built);
    EXPECT_EQ(expected, destination);
}

TEST(AsioTest, testCase_TestSimplePooledAsync_RawAndSerialised)
{
    SimpleTcpSettings settings;
    settings.connSettings.sendPoolMsgSize               = 4096;
    settings.connSettings.sendPoolMsgCount              = 4;
    settings.connSettings.maxAllowedUnsentAsyncMessages = 4;

    SyncEvent                  serverReceived;
    SyncEvent                  clientReceived;
    default_received_message_t serverMessage;
    default_received_message_t clientMessage;

    SimpleTcpServer server(
        22222,
        [&](default_received_message_ptr_t const& message)
        {
            serverMessage = *message;
            serverReceived.Signal();
        },
        settings);

    SimpleTcpClientList clients(
        [&](default_received_message_ptr_t const& message)
        {
            clientMessage = *message;
            clientReceived.Signal();
        },
        settings);

    const connection_t     serverAddress{"127.0.0.1", 22222};
    const char_buffer_t    raw{'A', '\0', 'B'};
    const char_buf_cspan_t payload{raw.data(), raw.size()};

    ASSERT_TRUE(clients.SendMessageToServerPooledAsync(serverAddress, payload, 666, 42, 7));
    ASSERT_TRUE(serverReceived.WaitForTime(3000));
    EXPECT_EQ(raw, serverMessage.body);

    const connection_t clientAddress{
        serverMessage.header.ReturnAddress,
        static_cast<uint16_t>(std::stoi(serverMessage.header.ReturnPort))};

    ASSERT_TRUE(server.SendMessageToClientPooledAsync(clientAddress, payload, 666, 42, 7));
    ASSERT_TRUE(clientReceived.WaitForTime(3000));
    EXPECT_EQ(raw, clientMessage.body);

    MyMessage expected;
    expected.FillMessage();

    ASSERT_TRUE(clients.SendMessageToServerPooledAsync(serverAddress, 666, expected, 43, 8));
    ASSERT_TRUE(serverReceived.WaitForTime(3000));
    EXPECT_TRUE(ToObject<MyMessage>(serverMessage.body) == expected);

    ASSERT_TRUE(server.SendMessageToClientPooledAsync(clientAddress, 666, expected, 43, 8));
    ASSERT_TRUE(clientReceived.WaitForTime(3000));
    EXPECT_TRUE(ToObject<MyMessage>(clientMessage.body) == expected);
}

TEST(AsioTest, testCase_TestAsyncSendBuffer_ReleasesLease)
{
    hgl::asio_compat::io_service_t io;
    auto                           connections = std::make_shared<TcpConnections>();

    TcpConnSettings settings;
    settings.sendPoolMsgSize               = 64;
    settings.sendPoolMsgCount              = 1;
    settings.maxAllowedUnsentAsyncMessages = 2;

    auto first = std::make_shared<TcpConnection>(
        io,
        connections,
        [](char_buf_cspan_t) { return size_t{0}; },
        [](char_buf_cspan_t) {},
        settings);

    auto second = std::make_shared<TcpConnection>(
        io,
        connections,
        [](char_buf_cspan_t) { return size_t{0}; },
        [](char_buf_cspan_t) {},
        settings);

    {
        auto buffer = first->AcquireAsyncSendBuffer(16);
        ASSERT_TRUE(static_cast<bool>(buffer));
        EXPECT_EQ(16u, buffer.Size());
        EXPECT_EQ(1u, first->NumberOfUnsentAsyncMessages());

        // A reservation is available, but the only pool slot is leased.
        EXPECT_FALSE(static_cast<bool>(first->AcquireAsyncSendBuffer(16)));
        EXPECT_EQ(1u, first->NumberOfUnsentAsyncMessages());
    }

    EXPECT_EQ(0u, first->NumberOfUnsentAsyncMessages());

    auto buffer = first->AcquireAsyncSendBuffer(16);
    ASSERT_TRUE(static_cast<bool>(buffer));

    EXPECT_FALSE(second->SendMessageAsync(std::move(buffer)));
    EXPECT_EQ(0u, first->NumberOfUnsentAsyncMessages());
    EXPECT_EQ(0u, second->NumberOfUnsentAsyncMessages());

    auto reused = first->AcquireAsyncSendBuffer(16);
    EXPECT_TRUE(static_cast<bool>(reused));
}

TEST(AsioTest, testCase_testNetUtils_GetIpAndSubnetMask)
{
    std::pair<std::string, std::string> details;
    ASSERT_NO_THROW(details = GetIpAddressAndNetmask(ADAPTER_ONE));
    EXPECT_TRUE(details.first == ADDRESS_ONE);
    EXPECT_TRUE(details.second == NETMASK_ONE);

    ASSERT_NO_THROW(details = GetIpAddressAndNetmask(ADAPTER_TWO));
    EXPECT_TRUE(details.first == ADDRESS_TWO);
    EXPECT_TRUE(details.second == NETMASK_TWO);
}

TEST(AsioTest, testCase_testNetUtils_GetIpAndSubnetMasks)
{
    std::vector<IPv4Adapter> adaptersAll;
    ASSERT_NO_THROW(adaptersAll = GetIPv4Adapters(eInterfaceFilter::All));
    EXPECT_FALSE(adaptersAll.empty());

    std::vector<IPv4Adapter> adaptersReal;
    ASSERT_NO_THROW(adaptersReal = GetIPv4Adapters(eInterfaceFilter::RealOnly));
    EXPECT_FALSE(adaptersReal.empty());

    EXPECT_TRUE(adaptersAll.size() >= adaptersReal.size());
}

#endif // DISABLE_ASIO_TESTS
