#pragma once

#include <chrono>
#include <memory>
#include <thread>
#include <random>
#include <execution>
#include <map>
#include <concurrent_unordered_map.h>

#include "util.h"
#include "atomic_vector.h"
#include "ticket_dispensor.h"
#include "stopwatch.h"
#include "atomic_stack.h"

namespace GL {
    template <void (*Func)(void), int MicrosecondWait = 50> class Taskable {
    protected:
        std::atomic<bool>
            alive;
        std::condition_variable
            wakeCondition;
        std::mutex
            wakeMutex;
        std::thread
            thread;
        std::wstring
            name;
    public:
        Taskable(std::wstring Name = L"unspecified")
            : alive{ 0 }, wakeMutex{}, wakeCondition{}, name{Name}
        {
            thread = std::thread{ [this] {
                while (!this->alive.load()) {};

#ifdef _WIN32
                // Do Windows-specific thread setup:
                HANDLE handle = (HANDLE)this->thread.native_handle();

                // Name the thread:
                std::wstring wthreadname = L"Taskable_" + name;
                HRESULT hr = SetThreadDescription(handle, wthreadname.c_str());
#endif

                // pre-warm this thread's heap
                for (int i = 0; i < 100000; i++) delete (new int(i));

                while (this->alive.load()) {
                    // Work until no more jobs are found
                    Func();

                    // go to sleep, to be awoken when new jobs are added
                    auto lock{ std::unique_lock(this->wakeMutex) };
                    // this->wakeCondition.wait(lock);
                    this->wakeCondition.wait_for(lock, std::chrono::microseconds(MicrosecondWait)); // std::chrono::microseconds(500)
                }
            } };

            alive.exchange(true);
        }
        Taskable(Taskable const&) = delete;
        Taskable(Taskable&&) = delete;
        Taskable& operator=(Taskable const&) = delete;
        Taskable& operator=(Taskable&&) = delete;
        ~Taskable() {
            if (alive) {
                alive = false; // indicate that new jobs cannot be started from this point                
                wakeCondition.notify_all();
                thread.join();
            }
        }

        void wake() { // try to wake-up the thread if it is sleeping. 
            wakeCondition.notify_one();
        };
    };

    void* malloc(size_t bytes) noexcept {
        if (bytes > (std::hardware_destructive_interference_size / 2))
            return ::_aligned_malloc(bytes, std::hardware_destructive_interference_size);
        else 
            return ::_aligned_malloc(bytes, sizeof(void*));
    };
    void mfree(void* ptr) noexcept {
        if (ptr) ::_aligned_free(ptr);
    };

    namespace util {         
        size_t get_thread_id() noexcept {
            static GL::ticket_dispensor<false>* parent_ticket_dispensor{ nullptr };
            class ticket_return {
            public:
                const size_t ticket;
            public:
                ticket_return() : ticket{ 0 } {
                    if (!parent_ticket_dispensor) parent_ticket_dispensor = new GL::ticket_dispensor<false>();
                    const_cast<size_t&>(ticket) = parent_ticket_dispensor->get_ticket();
                };
                ~ticket_return() {
                    if (parent_ticket_dispensor) parent_ticket_dispensor->return_ticket(ticket);
                };
            };
            thread_local ticket_return ticket;
            thread_local size_t out{ 0ull };
            if (!out) out = ticket.ticket;
            return out;
        };
        size_t get_actual_unique_thread_id() noexcept {
            thread_local size_t out{ GL::util::inline_hash(GL::util::get_current_epoch(), std::this_thread::get_id()) };
            return out;
        };        
        size_t get_hardware_thread_count() noexcept {
            return static_cast<size_t>(std::thread::hardware_concurrency());
        };

        static auto& rand_impl() {
            class impl_rand {
            public:
                class fast_rand {
                public:
                    fast_rand() : m_state() {};
                    using result_type = uint32_t;
                    static constexpr result_type(min)() { return 0; }
                    static constexpr result_type(max)() { return UINT32_MAX; }

                    __declspec(noinline) result_type operator()() noexcept {
                        return xorshift32(&m_state);
                        // return xorshift128(&m_state);
                    };
                    void discard(unsigned long long n) noexcept { unsigned long long i; i = 0;  for (; i < n; ++i) operator()(); };

                private:
                    class xorshift32_state {
                    public:
                        xorshift32_state() {
                            impl_pcg rand;
                            rand();
                            a = rand();
                        };
                        xorshift32_state(xorshift32_state const&) = delete;
                        xorshift32_state(xorshift32_state&&) = delete;
                        xorshift32_state& operator=(xorshift32_state const&) = delete;
                        xorshift32_state& operator=(xorshift32_state&&) = delete;
                        ~xorshift32_state() = default;

                        /*std::atomic<*/uint32_t/*>*/ a;
                    }; /* The state must be initialized to non-zero */
                    __declspec(noinline) static uint32_t xorshift32(xorshift32_state* state) {
                        /* Algorithm "xor" from p. 4 of Marsaglia, "Xorshift RNGs" */
                        uint32_t x = state->a;
                        x ^= x << 13;
                        x ^= x >> 17;
                        x ^= x << 5;
                        return state->a = x;
                    };

                    class xorshift64_state {
                    public:
                        xorshift64_state() {
                            impl_pcg rand;
                            rand();
                            a = rand();
                        };
                        xorshift64_state(xorshift64_state const&) = delete;
                        xorshift64_state(xorshift64_state&&) = delete;
                        xorshift64_state& operator=(xorshift64_state const&) = delete;
                        xorshift64_state& operator=(xorshift64_state&&) = delete;
                        ~xorshift64_state() = default;

                        /*std::atomic < */uint64_t/*>*/ a;
                    };
                    static uint64_t xorshift64(xorshift64_state* state) {
                        uint64_t x = state->a;
                        x ^= x << 13;
                        x ^= x >> 7;
                        x ^= x << 17;
                        return state->a = x;
                    };

                    class xorshift128_state {
                        /* struct xorshift128_state can alternatively be defined as a pair of uint64_t or a uint128_t where supported */
                    public:
                        xorshift128_state() {
                            impl_pcg rand;
                            rand();

                            x[0] = rand();
                            x[1] = rand();
                            x[2] = rand();
                            x[3] = rand();
                        };
                        xorshift128_state(xorshift128_state const&) = delete;
                        xorshift128_state(xorshift128_state&&) = delete;
                        xorshift128_state& operator=(xorshift128_state const&) = delete;
                        xorshift128_state& operator=(xorshift128_state&&) = delete;
                        ~xorshift128_state() = default;

                        std::atomic<uint32_t> x[4];
                    }; /* The state must be initialized to non-zero */
                    static uint32_t xorshift128(xorshift128_state* state) {
                        /* Algorithm "xor128" from p. 5 of Marsaglia, "Xorshift RNGs" */
                        uint32_t s = state->x[0];
                        uint32_t t = state->x[3].exchange(state->x[2].exchange(state->x[1].exchange(s)));
                        t ^= t << 11;
                        t ^= t >> 8;
                        return state->x[0] = t ^ s ^ (s >> 19);
                    };

                    xorshift32_state m_state;
                    // xorshift128_state m_state;
                };
                class impl_pcg {
                public:
                    using result_type = uint32_t;
                    static constexpr result_type(min)() { return 0; }
                    static constexpr result_type(max)() { return UINT32_MAX; }

                    impl_pcg() noexcept : m_state(0), m_inc(0), rd() { seed(); };
                    void seed() noexcept {
                        uint64_t s0 = uint64_t(rd()) << 31 | uint64_t(rd());
                        uint64_t s1 = uint64_t(rd()) << 31 | uint64_t(rd());
                        m_state = 0;
                        m_inc = (s1 << 1) | 1;
                        (void)operator()();
                        m_state += s0;
                        (void)operator()();
                    };
                    result_type operator()() const noexcept {
                        uint64_t oldstate = m_state.load();
                        m_state.store(oldstate * 6364136223846793005ULL + m_inc);
                        uint32_t xorshifted = uint32_t(((oldstate >> 18u) ^ oldstate) >> 27u);
                        int rot = oldstate >> 59u;
                        return (xorshifted >> rot) | (xorshifted << ((-rot) & 31));
                    };
                    void discard(unsigned long long n) const noexcept { unsigned long long i; i = 0;  for (; i < n; ++i) operator()(); };

                private:
                    mutable std::atomic_int64_t m_state;
                    uint64_t m_inc;
                    std::random_device rd;
                };

            private:
                mutable impl_pcg rand;
                mutable std::uniform_real_distribution<double> u;

                mutable std::unique_ptr<fast_rand> randFast;
                mutable std::uniform_real_distribution<double> u_fast;

            public:
                impl_rand() noexcept : rand(), u(0.0, 1.0), randFast(new fast_rand()), u_fast(0.0, 1.0) {
                    Random_Impl();
                };
                double Random(double t1 = 0.0, double t2 = 1.0) const noexcept { return Random_HighRes(t1, t2); };
                __declspec(noinline) double FastRandom(double t1 = 0.0, double t2 = 1.0) const noexcept { return FastRandom_HighRes(t1, t2); };
                __declspec(noinline) double random_base() const noexcept {
                    return FastRandom_Impl();
                };
            private:
                double Random_Impl() const noexcept {
                    return u(rand);
                };
                __declspec(noinline) double FastRandom_Impl() const noexcept {
                    return static_cast<double>(static_cast<uint64_t>(randFast->operator()()) * 0x1.0p-32);
                    // return u_fast.operator()(*randFast);
                };
                double Random_HighRes(double t1, double t2) const noexcept {
                    t2 -= t1;
                    t2 *= Random_Impl();
                    t1 += t2;
                    return t1;
                };
                __declspec(noinline) double FastRandom_HighRes(double t1, double t2) const noexcept {
                    t2 -= t1;
                    t2 *= FastRandom_Impl();
                    t1 += t2;
                    return t1;
                };
            };
            static impl_rand random_generator;
            return random_generator;
        };

        // 0..1
        double rand() {
            return rand_impl().Random(0.0, 1.0);
        };
        // 0..max or max..0
        double rand(double max) {
            if (max >= 0) return rand_impl().Random(0.0, max);
            else return rand_impl().Random(max, 0.0);
        };
        // min..max or max..min
        double rand(double min, double max) {
            if (max >= min) return rand_impl().Random(min, max);
            else return rand_impl().Random(max, min);
        };

        // 0..1
        double rand_fast() {
            return rand_impl().FastRandom(0.0, 1.0);
        };
        // 0..max or max..0
        double rand_fast(double max) {
            if (max >= 0) return rand_impl().FastRandom(0.0, max);
            else return rand_impl().FastRandom(max, 0.0);
        };
        // min..max or max..min
        double rand_fast(double min, double max) {
            if (max >= min) return rand_impl().FastRandom(min, max);
            else return rand_impl().FastRandom(max, min);
        };

        static long long _epoch = 0;
        static double _global_random = rand_impl().random_base();
        struct Wrap {
            static void UpdateEpoch(void) {
                GL::interlocked::exchange(_epoch, clock::ms());
                double new_rand = rand_impl().random_base();
                GL::interlocked::exchange(*reinterpret_cast<long long*>(&_global_random), *reinterpret_cast<long long*>(&new_rand));
            };
        };
        static Taskable<Wrap::UpdateEpoch, 50> _update_thread(L"TimeAndRandom");
        long long get_current_epoch() noexcept {
            return _epoch;
        };
        // 0..1
        double rand_very_fast() {
            return _global_random;
        };
        // 0..max or max..0
        double rand_very_fast(double max) {
            if (0 > max) return rand_very_fast(max, 0);
            return _global_random * max;
        };
        // min..max or max..min
        double rand_very_fast(double min, double max) {
            if (min > max) return rand_very_fast(max, min);
            return min + ((max - min) * _global_random);
        };

        namespace type_hash_impl {
            GL::type_hash_t get_next_ticket(size_t original_hash) noexcept {
                static GL::ticket_dispensor builtin_ticket_dispensor;
                static concurrency::concurrent_unordered_map<size_t, GL::type_hash_t> builtin_tickets;
                GL::type_hash_t& out = builtin_tickets.operator[](original_hash);
                if (out == 0) GL::interlocked::compare_exchange(out, GL::type_hash_t{ 0 }, static_cast<GL::type_hash_t>(builtin_ticket_dispensor.get_ticket() | (1 << 20)));
                return out;
            };
        };
    };
};