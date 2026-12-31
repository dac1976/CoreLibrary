#ifndef DISABLE_MESSAGEPOOL_TESTS

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <future>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

#include "Asio/MessagePool.hpp"
#include <gtest/gtest.h>

namespace {

constexpr std::size_t kReserved = 64;
constexpr int kDefaultValue = 17;
constexpr int kDirtyValue = 91;

struct ResetError {};
struct ConstructionError {};

// Identity and lifetime belong to the object itself. Resetting its contents
// by assignment preserves both, even when a dynamic allocation reuses an address.
struct ObjectIdentity {
    static std::atomic<unsigned> next;
    const unsigned id = ++next;
    const std::shared_ptr<int> lifetime = std::make_shared<int>(0);
};

std::atomic<unsigned> ObjectIdentity::next{0};

struct TestHeader {
    static thread_local unsigned resetFailures;
    int value = kDefaultValue;

    TestHeader& operator=(TestHeader&& other)
    {
        if (resetFailures != 0) {
            --resetFailures;
            throw ResetError{};
        }
        value = other.value;
        return *this;
    }
};

thread_local unsigned TestHeader::resetFailures = 0;

struct StructuredMessage : ObjectIdentity {
    TestHeader header;
    std::vector<char> body;
};

struct GenericMessage : ObjectIdentity {
    static thread_local unsigned resetFailures;
    static thread_local bool failConstruction;

    GenericMessage()
    {
        if (failConstruction) {
            failConstruction = false;
            throw ConstructionError{};
        }
    }

    GenericMessage& operator=(GenericMessage&& other)
    {
        if (resetFailures != 0) {
            --resetFailures;
            throw ResetError{};
        }
        value = other.value;
        payload = std::move(other.payload);
        return *this;
    }

    int value = kDefaultValue;
    std::vector<char> payload;
};

thread_local unsigned GenericMessage::resetFailures = 0;
thread_local bool GenericMessage::failConstruction = false;

struct Structured {
    using Pool = core_lib::asio::messages::MessagePool<TestHeader, StructuredMessage>;
    using Message = StructuredMessage;

    static std::unique_ptr<Pool> Make(std::size_t size)
    {
        return std::make_unique<Pool>(size, kReserved);
    }

    static std::shared_ptr<Message> Acquire(Pool& pool) { return pool.Acquire(kReserved); }
    static int& Value(Message& message) { return message.header.value; }
    static auto& Payload(Message& message) { return message.body; }
    static unsigned& ResetFailures() { return TestHeader::resetFailures; }
};

struct Generic {
    using Pool = core_lib::asio::messages::GenericMessagePool<GenericMessage>;
    using Message = GenericMessage;

    static std::unique_ptr<Pool> Make(std::size_t size)
    {
        return std::make_unique<Pool>(size);
    }

    static std::shared_ptr<Message> Acquire(Pool& pool) { return pool.Acquire(); }
    static int& Value(Message& message) { return message.value; }
    static auto& Payload(Message& message) { return message.payload; }
    static unsigned& ResetFailures() { return GenericMessage::resetFailures; }
};

template<class Api>
class MessagePoolTest : public ::testing::Test {};

using PoolTypes = ::testing::Types<Structured, Generic>;
TYPED_TEST_SUITE(MessagePoolTest, PoolTypes);

TYPED_TEST(MessagePoolTest, DefaultAndZeroCapacityUseDynamicMessages)
{
    using Api = TypeParam;
    using Pool = typename Api::Pool;
    Pool defaultPool;
    auto zeroPool = Api::Make(0);
    for (auto* pool : {&defaultPool, zeroPool.get()}) {
        EXPECT_EQ(pool->PoolSize(), 0u);
        auto first = Api::Acquire(*pool);
        auto second = Api::Acquire(*pool);
        ASSERT_TRUE(first);
        ASSERT_TRUE(second);
        EXPECT_NE(first.get(), second.get());
        EXPECT_EQ(Api::Value(*first), kDefaultValue);
        std::weak_ptr<int> lifetime = first->lifetime;
        first.reset();
        EXPECT_TRUE(lifetime.expired());
    }
}

TYPED_TEST(MessagePoolTest, ReusesSlotWithDefaultContents)
{
    using Api = TypeParam;
    std::shared_ptr<typename Api::Pool> pool(Api::Make(1));
    auto message = Api::Acquire(*pool);
    ASSERT_TRUE(message);
    const auto id = message->id;
    EXPECT_EQ(Api::Value(*message), kDefaultValue);
    EXPECT_TRUE(Api::Payload(*message).empty());
    Api::Value(*message) = kDirtyValue;
    Api::Payload(*message).push_back('x');
    message.reset();

    auto reused = Api::Acquire(*pool);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, id);
    EXPECT_EQ(Api::Value(*reused), kDefaultValue);
    EXPECT_TRUE(Api::Payload(*reused).empty());
    EXPECT_EQ(pool->PoolSize(), 1u);
}

TYPED_TEST(MessagePoolTest, ReusesSlotsInReverseReleaseOrder)
{
    using Api = TypeParam;
    std::shared_ptr<typename Api::Pool> pool(Api::Make(2));
    auto first = Api::Acquire(*pool);
    auto second = Api::Acquire(*pool);
    ASSERT_TRUE(first);
    ASSERT_TRUE(second);
    const auto firstId = first->id;
    const auto secondId = second->id;
    ASSERT_NE(firstId, secondId);
    first.reset();
    second.reset();

    auto lastReleased = Api::Acquire(*pool);
    auto firstReleased = Api::Acquire(*pool);
    ASSERT_TRUE(lastReleased);
    ASSERT_TRUE(firstReleased);
    EXPECT_EQ(lastReleased->id, secondId);
    EXPECT_EQ(firstReleased->id, firstId);
}

TYPED_TEST(MessagePoolTest, LastStrongOwnerReturnsSlotAndOldWeakHandleExpires)
{
    using Api = TypeParam;
    std::shared_ptr<typename Api::Pool> pool(Api::Make(1));
    auto pooled = Api::Acquire(*pool);
    ASSERT_TRUE(pooled);
    const auto id = pooled->id;
    auto copy = pooled;
    std::weak_ptr<typename Api::Message> weak = pooled;
    Api::Value(*pooled) = kDirtyValue;
    pooled.reset();
    EXPECT_FALSE(weak.expired());
    EXPECT_EQ(weak.lock().get(), copy.get());

    auto fallback = Api::Acquire(*pool);
    ASSERT_TRUE(fallback);
    EXPECT_NE(fallback->id, id);
    EXPECT_EQ(Api::Value(*fallback), kDefaultValue);
    EXPECT_EQ(Api::Value(*copy), kDirtyValue);
    std::weak_ptr<int> fallbackLifetime = fallback->lifetime;
    fallback.reset();
    EXPECT_TRUE(fallbackLifetime.expired());
    EXPECT_EQ(pool->PoolSize(), 1u);

    copy.reset();
    EXPECT_TRUE(weak.expired());
    auto reused = Api::Acquire(*pool);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, id);
    EXPECT_FALSE(weak.lock());
}

TYPED_TEST(MessagePoolTest, PooledLeaseExtendsPoolLifetimeButFallbackDoesNot)
{
    using Api = TypeParam;
    using Pool = typename Api::Pool;
    std::shared_ptr<Pool> pool(Api::Make(1));
    std::weak_ptr<Pool> weakPool = pool;
    auto pooled = Api::Acquire(*pool);
    auto fallback = Api::Acquire(*pool);
    ASSERT_TRUE(pooled);
    ASSERT_TRUE(fallback);
    ASSERT_NE(pooled->id, fallback->id);
    std::weak_ptr<int> slotLifetime = pooled->lifetime;
    std::weak_ptr<int> fallbackLifetime = fallback->lifetime;

    pool.reset();
    EXPECT_FALSE(weakPool.expired());
    EXPECT_FALSE(slotLifetime.expired());
    EXPECT_EQ(Api::Value(*pooled), kDefaultValue);
    // Leave no weak message handle retaining the pooled lease's control block.
    pooled.reset();
    EXPECT_TRUE(weakPool.expired());
    EXPECT_TRUE(slotLifetime.expired());
    EXPECT_FALSE(fallbackLifetime.expired());
    EXPECT_EQ(Api::Value(*fallback), kDefaultValue);
    fallback.reset();
    EXPECT_TRUE(fallbackLifetime.expired());
}

TYPED_TEST(MessagePoolTest, ReleaseResetFailureRetiresOnlyTheAffectedSlot)
{
    using Api = TypeParam;
    std::shared_ptr<typename Api::Pool> pool(Api::Make(2));
    auto failed = Api::Acquire(*pool);
    auto healthy = Api::Acquire(*pool);
    ASSERT_TRUE(failed);
    ASSERT_TRUE(healthy);
    const auto healthyId = healthy->id;
    std::weak_ptr<int> failedLifetime = failed->lifetime;
    Api::ResetFailures() = 1;
    failed.reset();
    const auto remainingFailures = Api::ResetFailures();
    Api::ResetFailures() = 0;
    EXPECT_EQ(remainingFailures, 0u);
    EXPECT_TRUE(failedLifetime.expired());
    EXPECT_EQ(pool->PoolSize(), 2u);

    auto fallback = Api::Acquire(*pool);
    ASSERT_TRUE(fallback);
    EXPECT_NE(fallback->id, healthyId);
    std::weak_ptr<int> fallbackLifetime = fallback->lifetime;
    fallback.reset();
    EXPECT_TRUE(fallbackLifetime.expired());

    healthy.reset();
    auto reused = Api::Acquire(*pool);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, healthyId);
}

TYPED_TEST(MessagePoolTest, BadWeakPtrLeavesTheOriginalSlotAvailable)
{
    using Api = TypeParam;
    auto unshared = Api::Make(1);
    const auto constructions = ObjectIdentity::next.load();
    EXPECT_THROW(Api::Acquire(*unshared), std::bad_weak_ptr);
    EXPECT_THROW(Api::Acquire(*unshared), std::bad_weak_ptr);

    // Give the same instance shared ownership and check that it serves
    // the acquisition without constructing a fallback message.
    std::shared_ptr<typename Api::Pool> shared(std::move(unshared));
    auto pooled = Api::Acquire(*shared);
    ASSERT_TRUE(pooled);
    EXPECT_EQ(ObjectIdentity::next.load(), constructions);
    std::weak_ptr<int> lifetime = pooled->lifetime;
    pooled.reset();
    EXPECT_FALSE(lifetime.expired());
}

TEST(StructuredMessagePoolTest, OversizedRequestBypassesAvailableSlot)
{
    auto pool = std::make_shared<Structured::Pool>(1, kReserved);
    EXPECT_EQ(pool->ReservedBodySize(), kReserved);
    auto oversized = pool->Acquire(kReserved + 1);
    auto boundary = pool->Acquire(kReserved);
    ASSERT_TRUE(oversized);
    ASSERT_TRUE(boundary);
    EXPECT_NE(oversized.get(), boundary.get());
    EXPECT_TRUE(oversized->body.empty());
    EXPECT_GE(oversized->body.capacity(), kReserved + 1);
    EXPECT_GE(boundary->body.capacity(), kReserved);

    std::weak_ptr<int> oversizedLifetime = oversized->lifetime;
    std::weak_ptr<int> slotLifetime = boundary->lifetime;
    oversized.reset();
    boundary.reset();
    EXPECT_TRUE(oversizedLifetime.expired());
    EXPECT_FALSE(slotLifetime.expired());
}

TEST(StructuredMessagePoolTest, RestoresReducedBodyCapacityOnAcquire)
{
    auto pool = std::make_shared<Structured::Pool>(1, kReserved);
    auto message = pool->Acquire(0);
    ASSERT_TRUE(message);
    const auto id = message->id;
    decltype(message->body) empty;
    message->body.swap(empty);
    ASSERT_LT(message->body.capacity(), kReserved);
    message.reset();

    auto reused = pool->Acquire(kReserved);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, id);
    EXPECT_TRUE(reused->body.empty());
    EXPECT_GE(reused->body.capacity(), kReserved);
}

TEST(StructuredMessagePoolTest, ReclaimsGrownBodyCapacityOnRelease)
{
    auto pool = std::make_shared<Structured::Pool>(1, kReserved);
    auto message = pool->Acquire(0);
    ASSERT_TRUE(message);
    const auto id = message->id;
    const auto initialCapacity = message->body.capacity();
    message->body.resize(initialCapacity + kReserved);
    const auto grownCapacity = message->body.capacity();
    message.reset();

    auto reused = pool->Acquire(0);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, id);
    EXPECT_TRUE(reused->body.empty());
    EXPECT_GE(reused->body.capacity(), kReserved);
    EXPECT_LT(reused->body.capacity(), grownCapacity);
}

TEST(StructuredMessagePoolTest, AcquireResetFailureReturnsSlotWhenCleanupSucceeds)
{
    auto pool = std::make_shared<Structured::Pool>(1, kReserved);
    auto original = pool->Acquire(kReserved);
    ASSERT_TRUE(original);
    const auto id = original->id;
    std::weak_ptr<int> lifetime = original->lifetime;
    original.reset();

    TestHeader::resetFailures = 1;
    EXPECT_THROW(pool->Acquire(kReserved), ResetError);
    const auto remainingFailures = TestHeader::resetFailures;
    TestHeader::resetFailures = 0;
    EXPECT_EQ(remainingFailures, 0u);
    EXPECT_FALSE(lifetime.expired());

    auto reused = pool->Acquire(kReserved);
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, id);
    EXPECT_EQ(reused->header.value, kDefaultValue);
    EXPECT_TRUE(reused->body.empty());
}

TEST(StructuredMessagePoolTest, AcquireResetFailureRetiresSlotWhenCleanupAlsoThrows)
{
    auto pool = std::make_shared<Structured::Pool>(1, kReserved);
    auto original = pool->Acquire(kReserved);
    ASSERT_TRUE(original);
    const auto id = original->id;
    std::weak_ptr<int> lifetime = original->lifetime;
    original.reset();

    TestHeader::resetFailures = 2;
    EXPECT_THROW(pool->Acquire(kReserved), ResetError);
    const auto remainingFailures = TestHeader::resetFailures;
    TestHeader::resetFailures = 0;
    EXPECT_EQ(remainingFailures, 0u);
    EXPECT_TRUE(lifetime.expired());
    EXPECT_EQ(pool->PoolSize(), 1u);

    auto fallback = pool->Acquire(kReserved);
    ASSERT_TRUE(fallback);
    EXPECT_NE(fallback->id, id);
    EXPECT_GE(fallback->body.capacity(), kReserved);
}

TEST(GenericMessagePoolTest, FailedFallbackConstructionLeavesCheckedOutSlotUsable)
{
    auto pool = std::make_shared<Generic::Pool>(1);
    auto original = pool->Acquire();
    ASSERT_TRUE(original);
    const auto id = original->id;
    original->value = kDirtyValue;

    GenericMessage::failConstruction = true;
    EXPECT_THROW(pool->Acquire(), ConstructionError);
    GenericMessage::failConstruction = false;
    EXPECT_EQ(original->value, kDirtyValue);
    EXPECT_EQ(pool->PoolSize(), 1u);

    original.reset();
    auto reused = pool->Acquire();
    ASSERT_TRUE(reused);
    EXPECT_EQ(reused->id, id);
    EXPECT_EQ(reused->value, kDefaultValue);
}

// All tasks wait on the same gate. Futures keep results alive until the
// acquisition phase ends, and worker exceptions are reported by get().
template<class Task>
auto LaunchTogether(std::size_t count, Task task)
{
    using Result = decltype(task(std::size_t{}));
    struct Readiness {
        std::mutex mutex;
        std::condition_variable condition;
        std::size_t count = 0;
    };
    const auto ready = std::make_shared<Readiness>();
    std::promise<void> start;
    const auto gate = start.get_future().share();
    std::vector<std::future<Result>> jobs;
    jobs.reserve(count);
    try {
        for (std::size_t i = 0; i < count; ++i) {
            jobs.push_back(std::async(std::launch::async,
                [ready, gate, task, i] {
                    {
                        std::lock_guard<std::mutex> lock(ready->mutex);
                        ++ready->count;
                    }
                    ready->condition.notify_one();
                    gate.wait();
                    return task(i);
                }));
        }
    } catch (...) {
        start.set_value();
        throw;
    }
    {
        std::unique_lock<std::mutex> lock(ready->mutex);
        ready->condition.wait(lock, [&] { return ready->count == count; });
    }
    start.set_value();
    return jobs;
}

TYPED_TEST(MessagePoolTest, ConcurrentAcquisitionAndReturnPreserveAllSlots)
{
    using Api = TypeParam;
    constexpr std::size_t slots = 3;
    constexpr std::size_t workers = 8;
    constexpr int rounds = 12;
    std::shared_ptr<typename Api::Pool> pool(Api::Make(slots));

    std::set<unsigned> pooledIds;
    {
        std::vector<std::shared_ptr<typename Api::Message>> initial;
        for (std::size_t i = 0; i < slots; ++i) {
            auto message = Api::Acquire(*pool);
            ASSERT_TRUE(message);
            pooledIds.insert(message->id);
            initial.push_back(std::move(message));
        }
    }
    ASSERT_EQ(pooledIds.size(), slots);

    for (int round = 0; round < rounds; ++round) {
        SCOPED_TRACE(round);
        auto acquisitions = LaunchTogether(workers, [pool](std::size_t) {
            return Api::Acquire(*pool);
        });
        std::vector<std::shared_ptr<typename Api::Message>> leases;
        for (auto& job : acquisitions) {
            leases.push_back(job.get());
        }

        std::set<const typename Api::Message*> addresses;
        std::size_t pooledCount = 0;
        for (auto& lease : leases) {
            ASSERT_TRUE(lease);
            ASSERT_TRUE(addresses.insert(lease.get()).second);
            pooledCount += pooledIds.count(lease->id);
            EXPECT_EQ(Api::Value(*lease), kDefaultValue);
            EXPECT_TRUE(Api::Payload(*lease).empty());
        }
        EXPECT_EQ(pooledCount, slots);
        EXPECT_EQ(pool->PoolSize(), slots);

        for (auto& lease : leases) {
            Api::Value(*lease) = kDirtyValue;
            Api::Payload(*lease).push_back('x');
        }
        auto releases = LaunchTogether(workers, [&leases](std::size_t i) {
            leases[i].reset();
        });
        for (auto& job : releases) {
            job.get();
        }
    }

    std::set<unsigned> finalIds;
    std::vector<std::shared_ptr<typename Api::Message>> finalLeases;
    for (std::size_t i = 0; i < slots; ++i) {
        auto lease = Api::Acquire(*pool);
        ASSERT_TRUE(lease);
        finalIds.insert(lease->id);
        EXPECT_EQ(Api::Value(*lease), kDefaultValue);
        EXPECT_TRUE(Api::Payload(*lease).empty());
        finalLeases.push_back(std::move(lease));
    }
    EXPECT_EQ(finalIds, pooledIds);
}

TEST(MessagePoolStatistics, AcquisitionAndRelease)
{
    struct TestHeader
    {
        std::uint32_t sequence{0};
        std::uint32_t messageType{0};
    };

    struct TestMessage
    {
        TestHeader        header;
        std::vector<char> body;
    };

    using pool_t = core_lib::asio::messages::MessagePool<TestHeader, TestMessage>;

    constexpr size_t poolSize         = 2;
    constexpr size_t reservedBodySize = 1024;

    auto pool = std::make_shared<pool_t>(poolSize, reservedBodySize);

    // Verify initial statistics.
    auto stats = pool->GetStatistics();

    EXPECT_EQ(stats.poolSize, 2u);
    EXPECT_EQ(stats.availableCount, 2u);
    EXPECT_EQ(stats.inUseCount, 0u);
    EXPECT_EQ(stats.peakInUseCount, 0u);
    EXPECT_EQ(stats.pooledCheckoutCount, 0u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 0u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 0u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 0u);
    EXPECT_EQ(stats.retiredSlotCount, 0u);

    // Acquire the first pooled message.
    auto first = pool->Acquire(512);

    ASSERT_NE(first, nullptr);
    EXPECT_GE(first->body.capacity(), reservedBodySize);

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 1u);
    EXPECT_EQ(stats.pooledCheckoutCount, 1u);

    // Copying a shared pointer must not affect occupancy.
    auto firstCopy = first;

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.pooledCheckoutCount, 1u);

    // Request an oversized message whilst a pool slot
    // is still available.
    auto oversized = pool->Acquire(2048);

    ASSERT_NE(oversized, nullptr);
    EXPECT_GE(oversized->body.capacity(), 2048u);

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 1u);
    EXPECT_EQ(stats.pooledCheckoutCount, 1u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 1u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 1u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 0u);

    // Acquire the remaining pooled message.
    auto second = pool->Acquire(reservedBodySize);

    ASSERT_NE(second, nullptr);

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 0u);
    EXPECT_EQ(stats.inUseCount, 2u);
    EXPECT_EQ(stats.peakInUseCount, 2u);
    EXPECT_EQ(stats.pooledCheckoutCount, 2u);

    // The pool is now exhausted. A normally sized
    // request should fall back to dynamic allocation.
    auto dynamic = pool->Acquire(512);

    ASSERT_NE(dynamic, nullptr);

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 0u);
    EXPECT_EQ(stats.inUseCount, 2u);
    EXPECT_EQ(stats.peakInUseCount, 2u);
    EXPECT_EQ(stats.pooledCheckoutCount, 2u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 2u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 1u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 1u);

    // An oversized request whilst the pool is exhausted
    // should still be classified as oversized.
    auto oversizedWhilstExhausted = pool->Acquire(4096);

    ASSERT_NE(oversizedWhilstExhausted, nullptr);

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.dynamicAcquisitionCount, 3u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 2u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 1u);
    EXPECT_EQ(stats.inUseCount, 2u);

    // Releasing a non-final shared pointer must not
    // return the message to the pool.
    first.reset();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 0u);
    EXPECT_EQ(stats.inUseCount, 2u);

    // Releasing the final reference returns the slot.
    firstCopy.reset();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 2u);

    // Reacquiring a released slot increments the
    // checkout counter.
    auto third = pool->Acquire(256);

    ASSERT_NE(third, nullptr);

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 0u);
    EXPECT_EQ(stats.inUseCount, 2u);
    EXPECT_EQ(stats.peakInUseCount, 2u);
    EXPECT_EQ(stats.pooledCheckoutCount, 3u);

    third.reset();

    // Releasing dynamic messages must not affect pooled
    // occupancy or cumulative acquisition counters.
    oversized.reset();
    dynamic.reset();
    oversizedWhilstExhausted.reset();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 2u);
    EXPECT_EQ(stats.pooledCheckoutCount, 3u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 3u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 2u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 1u);

    // Reset statistics whilst a pooled message is held.
    pool->ResetStatistics();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.poolSize, 2u);
    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 1u);
    EXPECT_EQ(stats.pooledCheckoutCount, 0u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 0u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 0u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 0u);
    EXPECT_EQ(stats.retiredSlotCount, 0u);

    // Release the final pooled message.
    second.reset();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 2u);
    EXPECT_EQ(stats.inUseCount, 0u);
    EXPECT_EQ(stats.peakInUseCount, 1u);

    // Reset whilst the pool is completely available.
    pool->ResetStatistics();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 2u);
    EXPECT_EQ(stats.inUseCount, 0u);
    EXPECT_EQ(stats.peakInUseCount, 0u);

    // Verify statistics invariants.
    EXPECT_EQ(stats.poolSize, stats.availableCount + stats.inUseCount + stats.retiredSlotCount);

    EXPECT_EQ(stats.dynamicAcquisitionCount,
              stats.oversizedAcquisitionCount + stats.exhaustedAcquisitionCount);

    EXPECT_GE(stats.peakInUseCount, stats.inUseCount);
}

TEST(MessagePoolStatistics, ZeroSizedPool)
{
    struct TestHeader
    {
        std::uint32_t sequence{0};
    };

    struct TestMessage
    {
        TestHeader        header;
        std::vector<char> body;
    };

    using pool_t = core_lib::asio::messages::MessagePool<TestHeader, TestMessage>;

    auto pool = std::make_shared<pool_t>(0, 1024);

    auto first  = pool->Acquire(512);
    auto second = pool->Acquire(2048);
    auto third  = pool->Acquire(1024);

    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(third, nullptr);

    auto stats = pool->GetStatistics();

    EXPECT_EQ(stats.poolSize, 0u);
    EXPECT_EQ(stats.availableCount, 0u);
    EXPECT_EQ(stats.inUseCount, 0u);
    EXPECT_EQ(stats.peakInUseCount, 0u);
    EXPECT_EQ(stats.pooledCheckoutCount, 0u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 3u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 1u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 2u);
    EXPECT_EQ(stats.retiredSlotCount, 0u);

    pool->ResetStatistics();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.dynamicAcquisitionCount, 0u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 0u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 0u);

    // Dynamic messages must remain valid after statistics
    // have been reset.
    EXPECT_GE(first->body.capacity(), 512u);
    EXPECT_GE(second->body.capacity(), 2048u);
    EXPECT_GE(third->body.capacity(), 1024u);
}

TEST(GenericMessagePoolStatistics, AcquisitionAndRelease)
{
    using pool_t = core_lib::asio::messages::GenericMessagePool<int>;

    auto pool = std::make_shared<pool_t>(2);

    auto stats = pool->GetStatistics();

    EXPECT_EQ(stats.poolSize, 2u);
    EXPECT_EQ(stats.availableCount, 2u);
    EXPECT_EQ(stats.inUseCount, 0u);
    EXPECT_EQ(stats.peakInUseCount, 0u);

    auto first  = pool->Acquire();
    auto second = pool->Acquire();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 0u);
    EXPECT_EQ(stats.inUseCount, 2u);
    EXPECT_EQ(stats.peakInUseCount, 2u);
    EXPECT_EQ(stats.pooledCheckoutCount, 2u);

    auto dynamic = pool->Acquire();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.inUseCount, 2u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 1u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 1u);
    EXPECT_EQ(stats.oversizedAcquisitionCount, 0u);

    first.reset();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 1u);
    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 2u);

    pool->ResetStatistics();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.inUseCount, 1u);
    EXPECT_EQ(stats.peakInUseCount, 1u);
    EXPECT_EQ(stats.pooledCheckoutCount, 0u);
    EXPECT_EQ(stats.dynamicAcquisitionCount, 0u);
    EXPECT_EQ(stats.exhaustedAcquisitionCount, 0u);

    second.reset();
    dynamic.reset();

    stats = pool->GetStatistics();

    EXPECT_EQ(stats.availableCount, 2u);
    EXPECT_EQ(stats.inUseCount, 0u);
    EXPECT_EQ(stats.peakInUseCount, 1u);
    EXPECT_EQ(stats.retiredSlotCount, 0u);
}

} // namespace

#endif // DISABLE_MESSAGEPOOL_TESTS
