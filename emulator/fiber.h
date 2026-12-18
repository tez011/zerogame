#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <coroutine>
#include <cstddef>
#include <exception>
#include <type_traits>

template <typename T, std::size_t C>
class MPMCQ {
public:
    constexpr static size_t hardware_interference_size = 64;
    static_assert(std::is_trivially_copyable<T>::value);
    static_assert(std::has_single_bit(C));

    struct Slot {
        alignas(std::max(hardware_interference_size, alignof(T))) std::array<std::byte, sizeof(T)> data;
        std::atomic_size_t turn;
    };
    alignas(hardware_interference_size) std::atomic_size_t m_head;
    alignas(hardware_interference_size) std::atomic_size_t m_tail;
    alignas(hardware_interference_size) std::array<Slot, C> m_slots;
    static_assert(sizeof(Slot) % hardware_interference_size == 0);

public:
    MPMCQ()
        : m_head(0)
        , m_tail(0)
    {
    }
    MPMCQ(const MPMCQ&) = delete;
    MPMCQ& operator=(const MPMCQ&) = delete;

    void push(const T& item)
    {
        size_t head = m_head.fetch_add(1, std::memory_order_relaxed);
        auto& slot = m_slots[head % C];
        size_t turn = (head / C) * 2, current_turn;
        while ((current_turn = slot.turn.load(std::memory_order_acquire)) != turn)
            slot.turn.wait(current_turn, std::memory_order_relaxed);

        memcpy(slot.data.data(), &item, sizeof(T));
        slot.turn.store((head / C) * 2 + 1, std::memory_order_release);
        slot.turn.notify_one();
    }
    bool try_push(const T& item)
    {
        size_t head = m_head.load(std::memory_order_acquire);
        while (true) {
            auto& slot = m_slots[head % C];
            if ((head / C) * 2 == slot.turn.load(std::memory_order_acquire)) {
                if (m_head.compare_exchange_strong(head, head + 1)) {
                    memcpy(slot.data.data(), &item, sizeof(T));
                    slot.turn.store((head / C) * 2 + 1, std::memory_order_release);
                    slot.turn.notify_one();
                    return true;
                } // else try again asap; the slot is correct but someone else pushed ahead of us
            } else {
                const size_t prev_head = head;
                head = m_head.load(std::memory_order_acquire);
                if (head == prev_head)
                    return false;
            }
        }
    }
    void pop(T& item)
    {
        size_t tail = m_tail.fetch_add(1, std::memory_order_relaxed);
        auto& slot = m_slots[tail % C];
        size_t turn = (tail / C) * 2 + 1, current_turn;
        while ((current_turn = slot.turn.load(std::memory_order_acquire)) != turn)
            slot.turn.wait(current_turn, std::memory_order_relaxed);

        memcpy(&item, slot.data.data(), sizeof(T));
        slot.turn.store((tail / C) * 2 + 2, std::memory_order_release);
        slot.turn.notify_all();
    }
    bool try_pop(T& item)
    {
        size_t tail = m_tail.load(std::memory_order_acquire);
        while (true) {
            auto& slot = m_slots[tail % C];
            if ((tail / C) * 2 + 1 == slot.turn.load(std::memory_order_acquire)) {
                if (m_tail.compare_exchange_strong(tail, tail + 1)) {
                    memcpy(&item, slot.data.data(), sizeof(T));
                    slot.turn.store((tail / C) * 2 + 2, std::memory_order_release);
                    slot.turn.notify_all();
                    return true;
                }
            } else {
                const size_t prev_tail = tail;
                tail = m_tail.load(std::memory_order_acquire);
                if (tail == prev_tail)
                    return false;
            }
        }
    }
    bool empty() const
    {
        return m_head.load(std::memory_order_relaxed) - m_tail.load(std::memory_order_relaxed) <= 0;
    }
};

class Scheduler {
    MPMCQ<std::coroutine_handle<>, 64> work;
    Scheduler() = default;
    ~Scheduler() = default;

public:
    void push(std::coroutine_handle<> h)
    {
        if (!work.try_push(h))
            std::abort();
    }
    std::coroutine_handle<> pop()
    {
        std::coroutine_handle<> h;
        work.pop(h);
        return h;
    }
    void drain()
    {
        std::coroutine_handle<> h;
        while (work.try_pop(h))
            ;
    }

    static Scheduler& instance()
    {
        static Scheduler i;
        return i;
    }
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;
    Scheduler(Scheduler&&) = delete;
    Scheduler& operator=(Scheduler&&) = delete;
};

struct Yield {
    bool await_ready() noexcept { return false; }
    void await_suspend(std::coroutine_handle<> h) noexcept
    {
        Scheduler::instance().push(h);
    }
    void await_resume() noexcept { }
};

template <typename T>
struct Task {
    struct promise_type {
        std::optional<T> result;
        std::coroutine_handle<> parent = std::noop_coroutine();

        Task get_return_object()
        {
            return Task { std::coroutine_handle<promise_type>::from_promise(*this) };
        }

        // Suspend on creation so the scheduler can manage the fiber's lifetime.
        std::suspend_always initial_suspend() noexcept { return { }; }
        // When this fiber finishes, transfer control back to the parent.
        struct final_awaiter {
            bool await_ready() noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> h) noexcept
            {
                return h.promise().parent;
            }
            void await_resume() noexcept { }
        };
        final_awaiter final_suspend() noexcept { return { }; }
        void return_value(T value) { result = std::move(value); }
        void unhandled_exception() { std::terminate(); }
    };

    std::coroutine_handle<promise_type> handle;

    explicit Task(std::coroutine_handle<promise_type> h) noexcept
        : handle(h)
    {
    }
    ~Task()
    {
        if (handle)
            handle.destroy();
    }
    Task(const Task&) = delete;
    Task(Task&& other) noexcept
        : handle(std::exchange(other.handle, nullptr))
    {
    }

    bool await_ready() noexcept
    {
        return handle.done();
    }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> parent) noexcept
    {
        // The parent has called `co_await me`. Immediately start running me.
        handle.promise().parent = parent;
        return handle;
    }
    T await_resume()
    {
        return std::move(*handle.promise().result);
    }
};

template <>
struct Task<void> {
    struct promise_type {
        std::coroutine_handle<> parent = std::noop_coroutine();

        Task<void> get_return_object() noexcept
        {
            return Task<void> { std::coroutine_handle<promise_type>::from_promise(*this) };
        }

        std::suspend_always initial_suspend() noexcept { return { }; }

        struct final_awaiter {
            bool await_ready() noexcept { return false; }
            std::coroutine_handle<> await_suspend(std::coroutine_handle<promise_type> h) noexcept
            {
                return h.promise().parent;
            }
            void await_resume() noexcept { }
        };
        final_awaiter final_suspend() noexcept { return { }; }
        void return_void() { }
        void unhandled_exception() { std::terminate(); }
    };

    std::coroutine_handle<promise_type> handle;

    explicit Task(std::coroutine_handle<promise_type> h) noexcept
        : handle(h)
    {
    }
    ~Task()
    {
        if (handle)
            handle.destroy();
    }
    Task(const Task&) = delete;
    Task(Task&& other) noexcept
        : handle(std::exchange(other.handle, nullptr))
    {
    }

    bool await_ready() noexcept
    {
        return handle.done();
    }
    std::coroutine_handle<> await_suspend(std::coroutine_handle<> parent) noexcept
    {
        // The parent has called `co_await me`. Immediately start running me.
        handle.promise().parent = parent;
        return handle;
    }
    void await_resume() noexcept { }
};

struct Process {
    struct promise_type {
        std::coroutine_handle<> parent = std::noop_coroutine();

        Process get_return_object() noexcept
        {
            return Process { };
        }

        struct initial_schedule {
            bool await_ready() noexcept { return false; }
            void await_suspend(std::coroutine_handle<> h) noexcept
            {
                Scheduler::instance().push(h);
            }
            void await_resume() noexcept { }
        };
        initial_schedule initial_suspend() noexcept { return { }; }
        std::suspend_never final_suspend() noexcept { return { }; }
        void return_void() { }
        void unhandled_exception() { std::terminate(); }
    };
};
