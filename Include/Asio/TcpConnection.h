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
 * \file TcpConnection.h
 * \brief File containing TCP connection class declaration.
 */

#ifndef TCPCONNECTION
#define TCPCONNECTION

#include "AsioDefines.h"
#include "Threads/SyncEvent.h"
#include <mutex>
#include <memory>
#include <deque>
#include <atomic>
#include <vector>
#include <cstdint>
#include <utility>

/*! \brief The core_lib namespace. */
namespace core_lib
{
/*! \brief The asio namespace. */
namespace asio
{
/*! \brief The tcp namespace. */
namespace tcp
{

/*! \brief Forward declaration of TCP connections class. */
class TcpConnections;

/*!
 * \brief TCP connection class.
 *
 * This class is the one of the fundamental building blocks for the other TCP networking classes.
 */
class TcpConnection final : public std::enable_shared_from_this<TcpConnection>
{
    using msg_ptr_t  = std::shared_ptr<defs::char_buffer_t>; // dynamic-only
    using msg_pool_t = std::vector<defs::char_buffer_t>;     // pool blocks (fixed-size)

    /*!
     * \brief Independently managed asynchronous send resources.
     *      * Retained by the connection and any outstanding send buffers.
     */
    struct AsyncSendState
    {
        AsyncSendState(size_t maxOutstanding, size_t poolMsgSize, size_t poolMsgCount);

        /*! \brief Reserve an outstanding asynchronous message slot. */
        bool TryReserve();

        /*! \brief Release an outstanding asynchronous message slot. */
        void ReleaseReservation() NO_EXCEPT_;

        /*! \brief Acquire an available pool buffer index. */
        bool TryAcquirePoolIndex(size_t& index);

        /*! \brief Return a pool buffer index. */
        void ReleasePoolIndex(size_t index) NO_EXCEPT_;

        /*! \brief Maximum permitted outstanding messages. */
        const size_t m_maxOutstanding;

        /*! \brief Configured size of each pooled buffer. */
        const size_t m_poolMsgSize;

        /*! \brief Current outstanding message reservations. */
        std::atomic_size_t m_numUnsentAsyncMessages{0};

        /*! \brief Available pool indices, managed as a LIFO free-list. */
        std::vector<size_t> m_availablePoolIndices;

        /*! \brief Mutex protecting the pool free-list. */
        std::mutex m_poolMutex;

        /*! \brief Pool slots with backing storage allocated on first use.. */
        msg_pool_t m_msgPool;

        // Stats counters for metrics related to async send
        std::atomic_size_t m_poolFallbacks{0};
        std::atomic_size_t m_oversizedAllocations{0};
        std::atomic_size_t m_outstandingLimitRejects{0};
    };

    /*!
     * \brief Move-only owner of a prepared asynchronous write.
     *      * Owns one outstanding message reservation and, where
     * applicable, an acquired pool buffer.
     */
    struct PendingWrite
    {
        enum class eKind : uint8_t
        {
            pool,
            dynamic
        };

        PendingWrite() NO_EXCEPT_ : kind{eKind::dynamic}, len{0}, poolIndex{0}
        {
        }

        ~PendingWrite();

        PendingWrite(const PendingWrite&)            = delete;
        PendingWrite& operator=(const PendingWrite&) = delete;

        PendingWrite(PendingWrite&& other) NO_EXCEPT_;
        PendingWrite& operator=(PendingWrite&& other) NO_EXCEPT_;

        /*! \brief Release all owned resources. */
        void Reset() NO_EXCEPT_;

        /*! \brief Retrieve the prepared message data. */
        const char* Data() const NO_EXCEPT_;

        /*! \brief Send state and outstanding reservation ownership. */
        std::shared_ptr<AsyncSendState> state;

        /*! \brief Type of backing storage. */
        eKind kind;

        /*! \brief Valid message length. */
        size_t len;

        /*! \brief Pool index when using pooled storage. */
        size_t poolIndex;

        /*! \brief Dynamically allocated backing storage. */
        msg_ptr_t dyn;
    };

    struct EnqueuePreparedSendHandler
    {
        std::shared_ptr<TcpConnection> self;
        PendingWrite                   write;

        EnqueuePreparedSendHandler(std::shared_ptr<TcpConnection> s, PendingWrite&& w) NO_EXCEPT_
            : self(std::move(s)),
              write(std::move(w))
        {
        }

        EnqueuePreparedSendHandler(const EnqueuePreparedSendHandler&)            = delete;
        EnqueuePreparedSendHandler& operator=(const EnqueuePreparedSendHandler&) = delete;

#ifdef USE_EXPLICIT_MOVE_
        EnqueuePreparedSendHandler(EnqueuePreparedSendHandler&& other) NO_EXCEPT_
            : self(std::move(other.self)),
              write(std::move(other.write))
        {
        }

        EnqueuePreparedSendHandler& operator=(EnqueuePreparedSendHandler&& other) NO_EXCEPT_
        {
            if (this != &other)
            {
                self  = std::move(other.self);
                write = std::move(other.write);
            }

            return *this;
        }
#elif defined(__cpp_noexcept_function_type)
        EnqueuePreparedSendHandler(EnqueuePreparedSendHandler&&) NO_EXCEPT_            = default;
        EnqueuePreparedSendHandler& operator=(EnqueuePreparedSendHandler&&) NO_EXCEPT_ = default;
#else
        EnqueuePreparedSendHandler(EnqueuePreparedSendHandler&&)            = default;
        EnqueuePreparedSendHandler& operator=(EnqueuePreparedSendHandler&&) = default;
#endif

        void operator()()
        {
            self->EnqueuePreparedSendOnStrand(std::move(write));
        }
    };

public:
    /*! \brief Default constructor - deleted. */
    TcpConnection() = delete;
    /*! \brief Deleted copy constructor. */
    TcpConnection(const TcpConnection&) = delete;
    /*! \brief Deleted copy assignment operator. */
    TcpConnection& operator=(const TcpConnection&) = delete;
    /*! \brief Deleted move constructor. */
    TcpConnection(TcpConnection&&) = delete;
    /*! \brief Deleted move assignment operator. */
    TcpConnection& operator=(TcpConnection&&) = delete;
    /*!
     * \brief Initialisation constructor.
     * \param[in] ioService - Reference to I/O service.
     * \param[in] connections - Reference to TCP connections object.
     * \param[in] checkBytesLeftToRead - Check bytes left to read callback.
     * \param[in] messageReceivedHandler - Message received handler callback.
     * \param[in] settings - structure containing connection options and behavioural settings.
     * \param[in] messageReceivedHandlerEx - Special callback for when socket is used for special
     * use cases where the message handler needs the endpoint details passed to it. If this is
     * defined then you ideally would set messageReceivedHandler = {}.
     * \param[in] checkBytesLeftToReadEx - Function object capable of decoding the message and
     * computing how many bytes are left until a complete message. Extended to take endpoint
     * details.
     */
    TcpConnection(asio_compat::io_service_t&                 ioService,
                  std::shared_ptr<TcpConnections> const&     connections,
                  defs::check_bytes_left_to_read_t const&    checkBytesLeftToRead,
                  defs::message_received_handler_t const&    messageReceivedHandler,
                  TcpConnSettings const&                     settings                 = {},
                  defs::message_received_handler_ex_t const& messageReceivedHandlerEx = {},
                  defs::check_bytes_left_to_read_ex_t const& checkBytesLeftToReadEx   = {});
    /*!
     * \brief [Deprecated] Initialisation constructor.
     * \param[in] ioService - Reference to I/O service.
     * \param[in] connections - Reference to TCP connections object.
     * \param[in] minAmountToRead - Minimum amount to read.
     * \param[in] checkBytesLeftToRead - Check bytes left to read callback.
     * \param[in] messageReceivedHandler - Message received handler callback.
     * \param[in] sendOption - Socket send option.
     * \param[in] maxAllowedUnsentAsyncMessages - Maximum allowed number of unsent async messages.
     * \param[in] sendPoolMsgSize - Default size of message in pool. Set to 0 to not use the pool
     * and instead use dynamic allocation.
     */
    TcpConnection(asio_compat::io_service_t&             ioService,
                  std::shared_ptr<TcpConnections> const& connections, size_t minAmountToRead,
                  defs::check_bytes_left_to_read_t const& checkBytesLeftToRead,
                  defs::message_received_handler_t const& messageReceivedHandler,
                  eSendOption                             sendOption = eSendOption::nagleOn,
                  size_t maxAllowedUnsentAsyncMessages               = MAX_UNSENT_ASYNC_MSG_COUNT,
                  size_t sendPoolMsgSize                             = 0);
    /*! \brief Default virtual destructor. */
    ~TcpConnection() = default;
    /*!
     * \brief Get mutable reference to the socket object.
     * \return Socket reference.
     */
    boost_tcp_t::socket& Socket();
    /*!
     * \brief Get a const reference to the socket object.
     * \return Const socket reference.
     */
    const boost_tcp_t::socket& Socket() const;
    /*!
     * \brief Connect to an endpoint.
     * \param[in] endPoint - Connection details of some endpoint.
     * \return True if connection successful, false otherwise.
     */
    bool Connect(const defs::connection_t& endPoint);
    /*! \brief Close this connection asynchronously. */
    void CloseConnectionAsync();
    /*! \brief Close this connection. */
    void CloseConnection();
    /*!
     * \brief Apply the socket options must be called after successful connect
     *        (in client mode) or successful accept (in server mode).
     * \return success flag.
     */
    bool ApplySocketOptions(defs::connection_t const& endPoint);
    /*! \brief Start aysnchronously reading data when available. */
    void StartAsyncRead(defs::connection_t const& endPoint);
    /*!
     * \brief Send an asynchronous message.
     * \param[in] message - Message buffer to send.
     * \return Returns true if posted async message, retruns false if failed to post message.
     *
     * Note if the unsent count reaches the max level it will block sending new
     * messages and return false.
     */
    bool SendMessageAsync(defs::char_buf_cspan_t message);

    /*! \brief Special SendBuffer that is used to hold acquired pool message details for an external
     * object to use to fill there message details into before then sending via the overloaded send
     * async function. */
    class SendBuffer
    {
    public:
        SendBuffer() NO_EXCEPT_ : m_write()
        {
        }

        SendBuffer(const SendBuffer&)            = delete;
        SendBuffer& operator=(const SendBuffer&) = delete;

#ifdef USE_EXPLICIT_MOVE_
        SendBuffer(SendBuffer&& other) NO_EXCEPT_ : m_write(std::move(other.m_write))
        {
        }

        SendBuffer& operator=(SendBuffer&& other) NO_EXCEPT_
        {
            m_write = std::move(other.m_write);
            return *this;
        }
#elif defined(__cpp_NO_EXCEPT__function_type)
        SendBuffer(SendBuffer&&) NO_EXCEPT_            = default;
        SendBuffer& operator=(SendBuffer&&) NO_EXCEPT_ = default;
#else
        SendBuffer(SendBuffer&&)            = default;
        SendBuffer& operator=(SendBuffer&&) = default;
#endif

        explicit operator bool() const NO_EXCEPT_
        {
            return static_cast<bool>(m_write.state);
        }

        char* Data() NO_EXCEPT_
        {
            if (!m_write.state)
            {
                return nullptr;
            }

            return m_write.state->m_msgPool[m_write.poolIndex].data();
        }

        char const* CData() NO_EXCEPT_
        {
            return Data();
        }

        size_t Size() const NO_EXCEPT_
        {
            return m_write.len;
        }

    private:
        friend class TcpConnection;

        PendingWrite m_write;
    };

    /*!
     * \brief Acquire the next avaiable send buffer fro mthe async send pool to use in external
     * caller to build message.
     * \param[in] wireBytes - required message size.
     * \return SendBUffer object.
     *
     * NOTE: this apprach is more performant then the usual send async because it allows the
     * external caller to fill the TcpConnection message pool item's memory directly, reducing
     * temporary buffers and copying.
     */
    SendBuffer AcquireAsyncSendBuffer(size_t wireBytes);
    /*!
     * \brief Send using TCP async a filled out SendBuffer.
     * \param[in] message - Message buffer to send; must be passed in as std::move(buffer).
     * \return Success flag
     *
     * NOTE: this apprach is more performant then the usual send async because it allows the
     * external caller to fill the TcpConnection message pool item's memory directly, reducing
     * temporary buffers and copying.
     */
    bool SendMessageAsync(SendBuffer buffer);
    /*!
     * \brief Send a synchronous message.
     * \param[in] message - Message buffer to send.
     * \return True if sent successfuilly, false otherwise.
     */
    bool SendMessageSync(defs::char_buf_cspan_t message);
    /*!
     * \brief Get number of unsent async messages.
     * \return Number of unsent messages
     */
    size_t NumberOfUnsentAsyncMessages() const;
    /*!
     * \brief Get async sending stats.
     * \return Stats object
     */
    AsyncSendStats GetAsyncSendStats() const;

private:
    /*!
     * \brief Is the connection closing?
     * \return True if closing, false otherwise.
     */
    bool IsClosing() const;
    /*! \brief Process closing of socket. */
    void ProcessCloseSocket();
    /*! \brief Self destruct this object. */
    void DestroySelf();
    /*! \brief Self destruct this object via a strand */
    void DestroySelfOnStrand();
    /*!
     * \brief Asyncrhonously read an amount.
     * \param[in] amountToRead - Number of bytes to read from socket.
     */
    void AsyncReadFromSocket(size_t amountToRead);
    /*!
     * \brief Read completion handler.
     * \param[in] error - Error flag if fault occurred.
     * \param[in] bytesReceived - Number of bytes received.
     * \param[in] bytesExpected - Number of bytes expected.
     */
    void ReadComplete(const boost_sys::error_code& error, size_t bytesReceived,
                      size_t bytesExpected);
    /*! \brief Initialise message pool. */
    void InitialiseMsgPool();
    /*
     * NOTE:
     * We intentionally prepare pool/dynamic buffers *before* posting to the strand
     * (to avoid per-send allocations when the pool is enabled). That means the pool
     * free-list can be accessed from arbitrary caller threads as well as the strand,
     * so it must be protected with a mutex.
     */
    /*!
     * \brief Enqueue a prepared send on the strand.
     * \param[in] w - Prepared pending write.
     */
    void EnqueuePreparedSendOnStrand(PendingWrite w);
    /*! \brief Start next write on strand */
    void StartNextWriteOnStrand();
    /*!
     * \brief Do async write on strand.
     * \param[in] w - The pending write object.
     */
    void DoAsyncWriteOnStrand(PendingWrite const& w);
    /*!
     * \brief Write completion handler.
     * \param[in] error - Error state code.
     * \param[in] bytesTransferred - Number of bytes sent.
     */
    void WriteCompleteOnStrand(const boost_sys::error_code& error, size_t bytesTransferred);
    /*!
     * \brief Discard queued asynchronous writes that have
     * not yet been initiated.
     *      * An in-flight write and its backing storage are retained
     * until its completion handler executes.
     *      * Must only be called from the connection strand.
     */
    void DiscardQueuedWritesOnStrand() NO_EXCEPT_;
    /*!
     * \brief Terminate the connection following a fatal
     * asynchronous write failure.
     *      * Must only be called from the connection strand.
     */
    void AbortAsyncWriteOnStrand();
    /*!
     * \brief Acquire the next pending write object for async send
     * \param[in] message - Message to send.
     */
    bool AcquirePendingWrite(defs::char_buf_cspan_t message, PendingWrite& w);
    /*!
     * \brief Get the effective receive message buffer reservation.
     */
    size_t ReceiveMessageReserveSize() const;
    /*!
     * \brief Check whether the requested additional read would
     * exceed the configured maximum message size or buffer limits.
     */
    bool IsReceiveSizeValid(size_t amountToRead) const;
    /*!
     * \brief Terminate the connection following a fatal
     * receive error.
     *      * Must only be called from the connection strand.
     */
    void AbortReceiveOnStrand();
    /*! \brief Check callbacks are correct */
    void CheckCallbacks();
    /*!
     * \brief Process the result of message validation and
     * determine the next receive size.
     *      * \param[in] numBytes - Number of remaining bytes reported
     * by the message validation callback.
     * \param[out] clearMsgBuf - Whether the accumulated message
     * buffer should be cleared.
     *      * \return Number of bytes to read next, or zero if
     * reception must stop.
     */
    size_t ProcessMessageResult(size_t numBytes, bool& clearMsgBuf);
    /*! \brief Helper for read complete to process received message */
    size_t ProcessMessage(bool& clearMsgBuf);
    /*! \brief Helper for read complete to process received message extended version */
    size_t ProcessMessageEx(bool& clearMsgBuf);
    /*!
     * \brief Retrieve a span covering the valid received message bytes.
     * \return Read-only span of the accumulated message.
     */
    defs::char_buf_cspan_t ReceivedMessage() const;
    /*! \brief Helper for new async send that acquires a pool buffer for external filling */
    bool PostPreparedWrite(PendingWrite&& write);

private:
    /*! \brief Access mutex for thread safety. */
    mutable std::mutex m_mutex;
    /*! \brief Connection close event. */
    threads::SyncEvent         m_closedEvent{eNotifyType::signalAllThreads,
                                             eResetCondition::manualReset,
                                             eIntialCondition::notSignalled};
    std::mutex                 m_closeMutex;
    bool                       m_closePosted{false};  // Protected by m_closeMutex.
    bool                       m_closeStarted{false}; // Connection strand only.
    asio_compat::io_service_t& m_ioService;
    /*! \brief Atomic closing connection flag. */
    std::atomic_bool m_closing{false};
    /*! \brief I/O service strand. */
    asio_compat::strand_t m_strand;
    /*! \brief Reference to TCP connections object. */
    std::weak_ptr<TcpConnections> m_connections;
    /*! \brief Check bytes left to read callback. */
    defs::check_bytes_left_to_read_t m_checkBytesLeftToRead;
    /*! \brief Check bytes left to read callback. */
    defs::check_bytes_left_to_read_ex_t m_checkBytesLeftToReadEx;
    /*! \brief Message received handler callback. */
    defs::message_received_handler_t m_messageReceivedHandler;
    /*! \brief Message received handler extended callback. */
    defs::message_received_handler_ex_t m_messageReceivedHandlerEx;
    /*Extended callbacks flag*/
    bool m_useExtendedCallbacks{false};
    /*! \brief Structure holding socket connection options and behavioural settings. */
    TcpConnSettings m_settings;
    /*! \brief Message buffer. */
    defs::char_buffer_t m_messageBuffer;
    /*! \brief Logical size of the accumulated received message. */
    size_t m_messageSize{0};
    /*! \brief Independently managed asynchronous send resources. */
    std::shared_ptr<AsyncSendState> m_asyncSendState;
    /*! \brief Pending async writes (strand-only). */
    std::deque<PendingWrite> m_pendingWrites;
    /*! \brief True if an async_write is currently in flight (strand-only). */
    bool m_writeInProgress{false};
    /*! \brief Connection end point details. */
    defs::connection_t m_endPoint;
    /*! \brief TCP socket. */
    boost_tcp_t::socket m_socket;
};

} // namespace tcp
} // namespace asio
} // namespace core_lib

#endif // TCPCONNECTION
