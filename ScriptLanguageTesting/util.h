#pragma once
#ifndef NOMINMAX 
#define NOMINMAX
#endif

#include <cstdarg>
#include <type_traits>
#include <tuple>
#include <ShlDisp.h>
#include <winnt.h>
#include <mutex>
#include <shared_mutex>
#include <functional>
#include <boost/type_index.hpp>

#pragma region iterator_definition
#define SETUP_ITERATOR(parentClassType, it_state)   \
		class Iterator {   \
		public:   \
			using thisType = typename it_state::thisType;   \
            friend class parentClassType; \
			using value_type = typename it_state::value_type;   \
			using difference_type = ptrdiff_t;   \
		protected:   \
			thisType* parent;   \
			it_state state;   \
		private:   \
			void Initialize() { state.Initialize(parent); };   \
			void ToBeginning() { state.ToBeginning(parent); };   \
			void ToEnd() { state.ToEnd(parent); };   \
			void Next() { state.Next(parent); };   \
			void Prev() { state.Prev(parent); };   \
			decltype(auto) Get() const { return state.Get(parent); };   \
			difference_type Distance(Iterator const& other) const { return state.Distance(other.state); };   \
		public:   \
			Iterator() = default;   \
            Iterator(thisType* _parent, bool toBeginning = true) : parent{ _parent }, state{} { Initialize(); if (toBeginning) ToBeginning(); else ToEnd(); };   \
			Iterator(thisType* _parent, it_state&& _state) : parent{ _parent }, state{ std::forward<it_state>(_state) } {  };   \
			Iterator(const Iterator& rhs) = default;   \
			Iterator(Iterator&& rhs) = default;   \
			Iterator& operator=(const Iterator& rhs) = default;   \
			Iterator& operator=(Iterator&& rhs) = default;   \
			~Iterator() = default;   \
            /*explicit operator bool() const { return state.Valid(parent); }; */  \
			bool operator==(const Iterator& rhs) const { return state == rhs.state; };   \
			bool operator!=(const Iterator& rhs) const { return !operator==(rhs); };   \
			Iterator& operator+=(difference_type n) { for (int i = 0; i < n; i++) Next(); return *this; };   \
			Iterator& operator-=(difference_type n) { for (int i = 0; i < n; i++) Prev(); return *this; };   \
			difference_type operator-(Iterator const& other) const { return Distance(other); };   \
			Iterator& operator-(difference_type dist) { for (int i = 0; i < dist; i++) Prev(); return *this; };   \
			Iterator& operator++() { Next(); return *this; };   \
			Iterator& operator--() { Prev(); return *this; };   \
			Iterator operator++(int) { Iterator out(*this); Next(); return out; };   \
			Iterator operator--(int) { Iterator out(*this); Prev(); return out; };   \
			Iterator begin() const { Iterator out(*this); out.ToBeginning(); return out; };   \
			Iterator end() const { Iterator out(*this); out.ToEnd(); return out; };   \
			decltype(auto) operator*() { return Get(); };   \
			decltype(auto) operator*() const { return Get(); };   \
			decltype(auto) operator->() { return &Get(); };   \
			decltype(auto) operator->() const { return &Get(); };   \
		};   \
		using iterator = Iterator;   \
		using const_iterator = Iterator;   \
		Iterator begin() const {   \
			typedef typename std::remove_const_t< typename std::remove_pointer_t< decltype(&*this) > > thisType;   \
			return Iterator(const_cast<thisType*>(this), true);   \
		};   \
		Iterator end() const {   \
			typedef typename std::remove_const_t< typename std::remove_pointer_t< decltype(&*this) > > thisType;   \
			return Iterator(const_cast<thisType*>(this), false);   \
		};   \
		Iterator cbegin() const { return begin(); };   \
		Iterator cend() const { return end(); };
#pragma endregion 

/// <summary>
/// Good Language namespace
/// </summary>
namespace GL {
    typedef uint32_t type_hash_t;

    /// <summary>
    /// reserves a contiguous memory block at least of size Bytes
    /// </summary>
    /// <param name="bytes"></param>
    /// <returns>pointer to the start of the contiguous memory block</returns>
    void* malloc(size_t bytes) noexcept;
    /// <summary>
    /// Free a contiguous memory block previously allocated by GL::malloc();
    /// </summary>
    /// <param name="ptr"></param>
    /// <returns></returns>
    void mfree(void* ptr) noexcept;
    /// <summary>
    /// Creates (and instantiates) memory for the requested object. 
    /// </summary>
    /// <typeparam name="T"></typeparam>
    /// <typeparam name="...Args"></typeparam>
    /// <param name="...args"></param>
    /// <returns>pointer to the requested object</returns>
    template<typename T, typename... Args> T* alloc(Args&&... args) {
        T* out = reinterpret_cast<T*>(malloc(sizeof(T)));
        if constexpr ((!std::is_pod_v<T>) || (sizeof...(args) > 0)) 
            new (out) T(std::forward<Args>(args)...);        
        return out;
    };
    /// <summary>
    /// free (and destroy) an object previously created using alloc(...)
    /// </summary>
    /// <typeparam name="T"></typeparam>
    /// <param name="p"></param>
    template<typename T> void free(T* p) {
        if constexpr (!std::is_pod_v<T>) 
            p->~T();        
        mfree(p);
    };

    /// <summary>
    /// Namespace wrapping the intrinsic atomic operations for various POD types.
    /// </summary>
    namespace interlocked {
        /// <summary>
        /// atomicly exchanges with the new value if the comparison matches. Supports integer types and pointer types. 
        /// </summary>
        /// <typeparam name="T"></typeparam>
        /// <param name="rhs"></param>
        /// <param name="compare"></param>
        /// <param name="exchange"></param>
        /// <returns>true if sucessful</returns>
        template <typename T> bool compare_exchange(T& rhs, T compare, T exchange) noexcept {
            if constexpr (std::is_pointer_v<T>) {
                return InterlockedCompareExchangePointerNoFence(reinterpret_cast<volatile PVOID*>(&rhs), exchange, compare) == compare;
            }
            else if constexpr (std::is_same_v<size_t, T>) {
                return InterlockedCompareExchangeNoFence(reinterpret_cast<volatile size_t*>(&rhs), exchange, compare) == compare;
            }
            else if constexpr (std::is_same_v<long long, T>) {
                return InterlockedCompareExchangeNoFence64(reinterpret_cast<volatile long long*>(&rhs), exchange, compare) == compare;
            }
            else if constexpr (std::is_same_v<unsigned long, T> || std::is_same_v<unsigned int, T>) {
                return InterlockedCompareExchangeNoFence(reinterpret_cast<volatile unsigned long*>(&rhs), exchange, compare) == compare;
            }
            else if constexpr (std::is_same_v<long, T> || std::is_same_v<int, T>) {
                return InterlockedCompareExchangeNoFence(reinterpret_cast<volatile long*>(&rhs), exchange, compare) == compare;
            }
            else if constexpr (std::is_same_v<uint16_t, T> || std::is_same_v<short, T>) {
                return InterlockedCompareExchangeNoFence16(reinterpret_cast<volatile short*>(&rhs), *reinterpret_cast<short*>(&exchange), *reinterpret_cast<short*>(&compare)) == *reinterpret_cast<short*>(&compare);
            }
            else if constexpr (std::is_same_v<char, T> || std::is_same_v<unsigned char, T>) {
                return InterlockedCompareExchangeNoFence8(reinterpret_cast<volatile char*>(&rhs), *reinterpret_cast<char*>(&exchange));
            }
            else {
                return InterlockedCompareExchangeNoFence(reinterpret_cast<volatile T*>(&rhs), exchange, compare) == compare;
            }
        };
        /// <summary>
        /// atomicly exchanges with the new value. Supports integer types and pointer types. 
        /// </summary>
        /// <typeparam name="T"></typeparam>
        /// <param name="rhs"></param>
        /// <param name="exchange"></param>
        /// <returns>the previous value</returns>
        template <typename T> T exchange(T& rhs, T exchange) noexcept {
            if constexpr (std::is_pointer_v<T>) {
                return reinterpret_cast<T>(InterlockedExchangePointerNoFence(reinterpret_cast<volatile PVOID*>(&rhs), exchange));
            }
            else if constexpr (std::is_same_v<size_t, T>) {
                return InterlockedExchangeNoFence(reinterpret_cast<volatile size_t*>(&rhs), exchange);
            }
            else if constexpr (std::is_same_v<long long, T>) {
                return InterlockedExchangeNoFence64(reinterpret_cast<volatile long long*>(&rhs), exchange);
            }
            else if constexpr (std::is_same_v<unsigned long, T> || std::is_same_v<unsigned int, T>) {
                return InterlockedExchangeNoFence(reinterpret_cast<volatile unsigned long*>(&rhs), exchange);
            }
            else if constexpr (std::is_same_v<long, T> || std::is_same_v<int, T>) {
                return InterlockedExchangeNoFence(reinterpret_cast<volatile long*>(&rhs), exchange);
            }
            else if constexpr (std::is_same_v<uint16_t, T> || std::is_same_v<short, T>) {
                short out{ InterlockedExchangeNoFence16(reinterpret_cast<volatile short*>(&rhs), *reinterpret_cast<short*>(&exchange)) };
                return *reinterpret_cast<T*>(&out);
            }
            else if constexpr (std::is_same_v<char, T> || std::is_same_v<unsigned char, T>) {
                char out{ InterlockedExchangeNoFence8(reinterpret_cast<volatile char*>(&rhs), *reinterpret_cast<char*>(&exchange)) };
                return *reinterpret_cast<T*>(&out);
            }
            else {
                return InterlockedExchangeNoFence(reinterpret_cast<volatile T*>(&rhs), exchange);
            }
        };
        /// <summary>
        /// atomicly increments by 1. Supports integer types. 
        /// </summary>
        /// <typeparam name="T"></typeparam>
        /// <param name="rhs"></param>
        /// <returns>the resulted incremented value</returns>
        template <typename T> T increment(T& rhs) noexcept {
            if constexpr (std::is_same_v<size_t, T>) {
                return InterlockedIncrementNoFence(reinterpret_cast<volatile size_t*>(&rhs));
            }
            else if constexpr (std::is_same_v<long long, T>) {
                return InterlockedIncrementNoFence64(reinterpret_cast<volatile long long*>(&rhs));
            }            
            else if constexpr (std::is_same_v<unsigned long, T> || std::is_same_v<unsigned int, T>) {
                return InterlockedIncrementNoFence(reinterpret_cast<volatile unsigned long*>(&rhs));
            }
            else if constexpr (std::is_same_v<long, T> || std::is_same_v<int, T>) {
                return InterlockedIncrementNoFence(reinterpret_cast<volatile long*>(&rhs));
            }
            else if constexpr (std::is_same_v<uint16_t, T> || std::is_same_v<short, T>) {
                return InterlockedIncrementNoFence16(reinterpret_cast<volatile short*>(&rhs));
            }
            else {
                return InterlockedIncrementNoFence(reinterpret_cast<volatile T*>(&rhs));
            }
        };
        /// <summary>
        /// atomicly decrements by 1. Supports integer types. 
        /// </summary>
        /// <typeparam name="T"></typeparam>
        /// <param name="rhs"></param>
        /// <returns>the resulted decremented value</returns>
        template <typename T> T decrement(T& rhs) noexcept {
            if constexpr (std::is_same_v<size_t, T>) {
                return InterlockedDecrementNoFence(reinterpret_cast<volatile size_t*>(&rhs));
            }
            else if constexpr (std::is_same_v<long long, T>) {
                return InterlockedDecrementNoFence64(reinterpret_cast<volatile long long*>(&rhs));
            }
            else if constexpr (std::is_same_v<unsigned long, T> || std::is_same_v<unsigned int, T>) {
                return InterlockedDecrementNoFence(reinterpret_cast<volatile unsigned long*>(&rhs));
            }
            else if constexpr (std::is_same_v<long, T> || std::is_same_v<int, T>) {
                return InterlockedDecrementNoFence(reinterpret_cast<volatile long*>(&rhs));
            }
            else if constexpr (std::is_same_v<uint16_t, T> || std::is_same_v<short, T>) {
                return InterlockedDecrementNoFence16(reinterpret_cast<volatile short*>(&rhs));
            }
            else {
                return InterlockedDecrementNoFence(reinterpret_cast<volatile T*>(&rhs));
            }
        };
        /// <summary>
        /// atomicly adds the additional value. Supports integer types. 
        /// </summary>
        /// <typeparam name="T"></typeparam>
        /// <param name="rhs"></param>
        /// <param name="add"></param>
        /// <returns>the resulted incremented value</returns>
        template <typename T> T add(T& rhs, T add) noexcept {
            if constexpr (std::is_same_v<size_t, T>) {
                return InterlockedAddNoFence(reinterpret_cast<volatile size_t*>(&rhs), add);
            }
            else if constexpr (std::is_same_v<long long, T>) {
                return InterlockedAddNoFence64(reinterpret_cast<volatile long long*>(&rhs), add);
            }
            else if constexpr (std::is_same_v<unsigned long, T> || std::is_same_v<unsigned int, T>) {
                return InterlockedAddNoFence(reinterpret_cast<volatile unsigned long*>(&rhs), add);
            }
            else if constexpr (std::is_same_v<long, T> || std::is_same_v<int, T>) {
                return InterlockedAddNoFence(reinterpret_cast<volatile long*>(&rhs), add);
            }
            else if constexpr (std::is_same_v<uint16_t, T> || std::is_same_v<short, T>) {
                return InterlockedAddNoFence16(reinterpret_cast<volatile short*>(&rhs), *reinterpret_cast<short*>(&add));
            }
            else {
                return InterlockedAddNoFence(reinterpret_cast<volatile T*>(&rhs), add);
            }
        };
    };

    // utilities
    namespace util {
        __forceinline static void hash(size_t& seed) { };
        template <typename T, typename... Rest> __forceinline static void hash(size_t& seed, T const& v, Rest const&... rest) {
            if constexpr (std::is_same_v<size_t, typename std::remove_reference_t<typename std::decay<T>>>) {
                seed ^= v + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            }
            if constexpr (std::is_same_v<double, typename std::remove_reference_t<typename std::decay<T>>>) {
                seed ^= *(size_t*)(void*)(&v) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            }
            else {
                std::hash<T> hasher{};
                seed ^= hasher(v) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
            }
            hash(seed, rest...);
        };
        template <typename T, typename... Rest> __forceinline static size_t inline_hash(T const& v, Rest const&... rest) {
            size_t seed{ 0 };
            hash(seed, v, rest...);
            return seed;
        };

        // returns the thread ID of the current, requesting thread from [1, inf). Thread IDs will be re-used once a thread terminates, resulting in low-digit IDs e.g. in practice the id's are between [1,20)
        size_t get_thread_id() noexcept;
        // get the approximate count of milliseconds since the application launched. 
        long long get_current_epoch() noexcept;
        // return the number of threads on the current hardware. 
        size_t get_hardware_thread_count() noexcept;
        // returns a unique ID for this exact instance of a thread
        size_t get_actual_unique_thread_id() noexcept;

        // 0..1
        double rand();
        // 0..max or max..0
        double rand(double max);
        // min..max or max..min
        double rand(double min, double max);
        // 0..1 (faster, but not truly random)
        double rand_fast();
        // 0..max or max..0 (faster, but not truly random)
        double rand_fast(double max);
        // min..max or max..min (faster, but not truly random)
        double rand_fast(double min, double max);
        // 0..1
        double rand_very_fast();
        // 0..max or max..0
        double rand_very_fast(double max);
        // min..max or max..min
        double rand_very_fast(double min, double max);

        namespace type_hash_impl {
            GL::type_hash_t get_next_ticket(size_t hash) noexcept;
        };

        template<typename T>
        struct type_hash {
            static GL::type_hash_t hash_code() noexcept {
                static GL::type_hash_t hash{ type_hash_impl::get_next_ticket(boost::typeindex::type_id<T>().type_info().hash_code()) };
                return hash;
            };
            static const char* name() noexcept {
                return typeid(T).name();
            };
        };
    };

    /// <summary>
    /// Iterator that steps through a list, without needing to instance the whole list. 
    /// </summary>
    /// <typeparam name="Type"></typeparam>
    template<typename Type = size_t> class sequence {
    private:
        Type min;
        Type max;
        Type step;

        static std::tuple<Type, Type, Type> DetermineSteps(Type N0, Type N1, Type Step) {
            if (Step >= 0) {
                // want to go from small to large
                if (N1 >= N0) {
                    return { N0, N1, Step };
                }
                else {
                    return { N1, N0, Step };
                }
            }
            else {
                // want to go from large to small
                if (N1 >= N0) {
                    return { N1, N0, Step };
                }
                else {
                    return { N0, N1, Step };
                }
            }
        };

    public:
        sequence(Type N0, Type N1, Type Step) {
            std::tie(min, max, step) = DetermineSteps(std::move(N0), std::move(N1), std::move(Step));
        };
        sequence() : sequence(0, 0, 1) {};
        sequence(Type N) : sequence(0, N, 1) {};
        sequence(Type N0, Type N1) : sequence(N0, N1, 1) {};

        class Iterator { // : public std::iterator<std::random_access_iterator_tag, Type>
        public:
            using iterator_category = std::random_access_iterator_tag;
            using value_type = Type;
            using difference_type = ptrdiff_t;
            using pointer = Type*;
            using reference = Type&;

            Iterator() : _ptr(0), _min(0), _step(1) {}
            Iterator(Type rhs, Type min, Type step) : _ptr(rhs), _min(min), _step(step) {}
            Iterator(const Iterator& rhs) : _ptr(rhs._ptr), _min(rhs._min), _step(rhs._step) {}

            inline Iterator& operator+=(difference_type rhs) { _ptr += static_cast<Type>(rhs) * _step; return *this; }
            inline Iterator& operator-=(difference_type rhs) { _ptr -= static_cast<Type>(rhs) * _step; return *this; }
            inline Type& operator*() { return _ptr; }
            inline Type* operator->() { return &_ptr; }
            inline Type operator[](difference_type rhs) { return static_cast<Type>(_min + static_cast<Type>(rhs) * _step); }
            inline const Type& operator*() const { return _ptr; }
            inline const Type* operator->() const { return &_ptr; }
            inline const Type operator[](difference_type rhs) const { return static_cast<Type>(_min + static_cast<Type>(rhs) * _step); }

            inline Iterator& operator++() { _ptr += _step; return *this; }
            inline Iterator& operator--() { _ptr -= _step; return *this; }
            inline Iterator operator++(int) { Iterator tmp(*this); _ptr += _step; return tmp; }
            inline Iterator operator--(int) { Iterator tmp(*this); _ptr -= _step; return tmp; }
            inline difference_type operator-(const Iterator& rhs) const { return (_ptr - rhs._ptr) / _step; }
            inline Iterator operator+(difference_type rhs) const { return Iterator(_ptr + static_cast<Type>(rhs) * _step, _min, _step); }
            inline Iterator operator-(difference_type rhs) const { return Iterator(_ptr - static_cast<Type>(rhs) * _step, _min, _step); }
            friend inline Iterator operator+(difference_type lhs, const Iterator& rhs) { return Iterator((static_cast<Type>(lhs) * rhs._step) + rhs._ptr, rhs._min, rhs._step); }
            friend inline Iterator operator-(difference_type lhs, const Iterator& rhs) { return Iterator((static_cast<Type>(lhs) * rhs._step) - rhs._ptr, rhs._min, rhs._step); }

            inline bool operator==(const Iterator& rhs) const { return _ptr == rhs._ptr; }
            inline bool operator!=(const Iterator& rhs) const { return _ptr != rhs._ptr; }
            inline bool operator>(const Iterator& rhs) const { return _ptr > rhs._ptr; }
            inline bool operator<(const Iterator& rhs) const { return _ptr < rhs._ptr; }
            inline bool operator>=(const Iterator& rhs) const { return _ptr >= rhs._ptr; }
            inline bool operator<=(const Iterator& rhs) const { return _ptr <= rhs._ptr; }

        protected:
            Type _min;
            Type _ptr;
            Type _step;
        };

        using iterator = Iterator;
        using const_iterator = iterator;

        auto begin() { return Iterator(min, min, step); };
        auto end() { return Iterator(max, min, step); };
        auto cbegin() const { return iterator(min, min, step); };
        auto cend() const { return iterator(max, min, step); };
        auto begin() const { return iterator(min, min, step); };
        auto end() const { return iterator(max, min, step); };
    };

    // Deferred Objects (instantiate when needed or used)
    // Thread-safe wrapper that only initializes an object when actually used. May simply never initialize an object if never used. 
    template <typename T> class deferred {
    private:
        //static auto& shared_allocator() {
        //    static GL::atomic_allocator<T> alloc;
        //    return alloc;
        //};
        T* ptr;
        std::unique_ptr<T> p;
    public:
        deferred() : ptr{ nullptr } {};
        //deferred(T* data) : ptr{ data } {};
        deferred(deferred const& rhs) = delete; 
        deferred(deferred&& rhs) = delete; 
        deferred& operator=(deferred const&) = delete;
        deferred& operator=(deferred&& rhs) = delete;
        __declspec(noinline) ~deferred() noexcept {
            ptr = nullptr;
            p.reset(nullptr);

            //if (ptr != nullptr) {
            //    //shared_allocator().Free(ptr);

            //    ptr = nullptr;
            //}
        };

        bool valid() const {
            return ptr;
        };
        T* operator->() const {            
            if (!ptr) {
                if constexpr (std::is_constructible_v<T>) {
                    //auto* newPtr = shared_allocator().Alloc();
                    auto pTemp = std::make_unique<T>();
                    auto* newPtr = pTemp.get();
                    if (InterlockedCompareExchangePointerNoFence(reinterpret_cast<volatile PVOID*>(reinterpret_cast<PVOID*>(const_cast<T**>(&ptr))), newPtr, nullptr) != nullptr) {

                        //shared_allocator().Free(newPtr);
                    }
                    else {
                        const_cast<deferred*>(this)->p = std::move(pTemp);
                    }
                }
                else {
                    std::string error = std::string("Cannot construct type \"") + typeid(T).name() + "\"";
                    throw std::runtime_error(error);
                }
            }
            return ptr;
        };
        T& operator*() const {
            return *operator->();
        };
        operator bool() const { return valid(); };
    };

    // a fast alternative to the GoodLang::fast_shared_mutex when prioritizing readers over writers. 
    class fast_shared_mutex {
    private:
        mutable std::atomic<long long> mut; // Read, Write

    public:
        fast_shared_mutex() : mut{ 0 } {};
        fast_shared_mutex(fast_shared_mutex const&) : mut{ 0 } {};
        fast_shared_mutex(fast_shared_mutex&&) noexcept : mut{ 0 } {};
        fast_shared_mutex& operator=(fast_shared_mutex const&) { return *this; };
        fast_shared_mutex& operator=(fast_shared_mutex&&) noexcept { return *this; };
        ~fast_shared_mutex() noexcept = default;

        bool try_lock() const {
            long long read, planned;
            read = planned = mut.load(std::memory_order::memory_order_relaxed);
            if (reinterpret_cast<short*>(&planned)[0] == 0) { // no readers...
                if (++reinterpret_cast<short*>(&planned)[1] == 1) { // we're the only writer...
                    if (mut.compare_exchange_weak(read, planned, std::memory_order::memory_order_acq_rel)) {
                        return true; 
                    }
                }
            }
            return false;
        };
        void unlock() const {
            long long read, planned;
            while (true) {
                read = planned = mut.load(std::memory_order::memory_order_relaxed);
                --reinterpret_cast<short*>(&planned)[1];
                if (mut.compare_exchange_weak(read, planned, std::memory_order::memory_order_acq_rel)) {
                    break; 
                }
            }
        };
        void lock() const {
            while (!try_lock()) {}
        };
        bool try_lock_shared() const {
            long long read{ mut.fetch_add(1, std::memory_order::memory_order_relaxed) + 1 }; // immediately increments the Read count, leaves the writer count alone
            if (
                (reinterpret_cast<short*>(&read)[0] >= 1) // we are allowed to read with other readers...
                && (reinterpret_cast<long*>(&read)[1] == 0) // so long as there are no writers...
                ) {
                return true;
            }
            else {
                mut.fetch_add(-1, std::memory_order::memory_order_relaxed); // failure -- undo our mistake.
                return false;
            }
        };
        void unlock_shared() const {
            mut.fetch_add(-1, std::memory_order::memory_order_relaxed);
        };
        void lock_shared() const {
            long long read{ mut.fetch_add(1, std::memory_order::memory_order_relaxed) + 1 }; // immediately increments the Read count, leaves the writer count alone
            while (reinterpret_cast<long*>(&read)[1] != 0) {
                read = mut.load(std::memory_order::memory_order_relaxed);
            }
        };

        // if you already hold a shared_lock and want to upgrade to a hard lock without releasing.
        // Returns true if this ideal scenario was successful. Returns false otherwise.
        bool upgrade_lock() const {
            long long read, planned;
            // increment the write count and decrement our read count...
            //for (int i = 0; i < 40; ++i) {
            planned = read = mut.load(std::memory_order::memory_order_relaxed);
            if (++reinterpret_cast<short*>(&planned)[1] == 1) { // we're the only writer...					
                if (--reinterpret_cast<short*>(&planned)[0] == 0) { // we're the only reader...		
                    if (mut.compare_exchange_weak(read, planned, std::memory_order::memory_order_relaxed)) {
                        return true;
                    }
                }
            }
            //else {
            //	break;
            //}
        //}

            unlock_shared();
            lock();

            return false;
        };
    };

    class fast_exclusive_mutex {
    private:
        mutable RTL_CRITICAL_SECTION mut;

    public:
        fast_exclusive_mutex() : mut{ 0 } {
            InitializeCriticalSection(&mut);
        };
        fast_exclusive_mutex(fast_exclusive_mutex const&) : mut{ 0 } {
            InitializeCriticalSection(&mut);
        };
        fast_exclusive_mutex(fast_exclusive_mutex&&) noexcept : mut{ 0 } {
            InitializeCriticalSection(&mut);
        };
        fast_exclusive_mutex& operator=(fast_exclusive_mutex const&) { return *this; };
        fast_exclusive_mutex& operator=(fast_exclusive_mutex&&) noexcept { return *this; };
        ~fast_exclusive_mutex() noexcept {
            DeleteCriticalSection(&mut);
        };

        void lock() const {
            EnterCriticalSection(&mut);
        };
        void unlock() const {
            LeaveCriticalSection(&mut);
        };
    };

    // Thread-safe wrapper that only initializes an object when actually used. Allows locking the object (shared or exclusive)
    template <class T> 
    class shared_lockable {
    private:
        deferred<T> obj;
        fast_shared_mutex mut;

    public:
        using type = T;

        class locked {
        private:
            T& obj;
            fast_shared_mutex* mut;
        public: 
            locked(T& _obj, fast_shared_mutex& _mut) : obj(_obj), mut(&_mut) {
                mut->lock();
            };
            locked(locked const&) = delete;
            locked(locked&&) = delete;
            locked& operator=(locked const&) = delete;
            locked& operator=(locked&&) = delete;
            ~locked() {
                if (mut) mut->unlock();
            };

            void unlock() {
                if (mut) {
                    mut->unlock();
                    mut = nullptr;
                }
            };
            T* operator->() {
                return &obj;
            };
            T& operator*() {
                return obj;
            };
            const T* operator->() const {
                return &obj;
            };
            const T& operator*() const {
                return obj;
            };

        };
        class shared_locked {
        private:
            T& obj;
            fast_shared_mutex* mut;
            bool upgraded;
        public:
            shared_locked(T& _obj, fast_shared_mutex& _mut) : obj(_obj), mut(&_mut), upgraded(false) {
                mut->lock_shared();
            };
            shared_locked(shared_locked const&) = delete;
            shared_locked(shared_locked&&) = delete;
            shared_locked& operator=(shared_locked const&) = delete;
            shared_locked& operator=(shared_locked&&) = delete;
            ~shared_locked() {
                unlock_shared();
            };
            void unlock_shared() {
                if (mut) {
                    if (upgraded) mut->unlock(); 
                    else mut->unlock_shared();
                    mut = nullptr;
                }
            };
            void upgrade_lock() {
                if (mut && !upgraded) {
                    upgraded = true;
                    mut->upgrade_lock();
                }
            };
            T* operator->() {
                return &obj;
            };
            T& operator*() {
                return obj;
            };
            const T* operator->() const {
                return &obj;
            };
            const T& operator*() const {
                return obj;
            };
        };

        shared_lockable() = default;
        shared_lockable(shared_lockable const& rhs) {
            auto locked1 = std::shared_lock(rhs.mut);
            *obj = *rhs.obj;
        };
        shared_lockable(shared_lockable && rhs) {
            auto locked1 = std::scoped_lock(rhs.mut);
            *obj = std::move(*rhs.obj);
        };
        shared_lockable& operator=(shared_lockable const& rhs) {
            auto locked1 = std::shared_lock(rhs.mut);
            auto locked2 = std::scoped_lock(mut);
            *obj = *rhs.obj;
            return *this;
        };
        shared_lockable& operator=(shared_lockable&& rhs) {
            auto locked1 = std::scoped_lock(rhs.mut);
            auto locked2 = std::scoped_lock(mut);
            *obj = std::move(*rhs.obj);
            return *this;
        };
        __declspec(noinline) ~shared_lockable() noexcept = default;

    public:
        locked lock() const {
            return locked(*const_cast<shared_lockable*>(this)->obj, const_cast<shared_lockable*>(this)->mut);
        };
        shared_locked lock_shared() const {
            return shared_locked(*const_cast<shared_lockable*>(this)->obj, const_cast<shared_lockable*>(this)->mut);
        };
        operator bool() const { return (bool)obj; };
    };

    namespace utilities {
        /// <summary>
        /// FinallyImpl implements a Finally. The template parameter F is the function type to be called when the finally is destructed. F must have the signature void().
        /// </summary>
        /// <typeparam name="F"></typeparam>
        template <typename F> class FinallyImpl /*: public Finally*/ {
        public:
            inline FinallyImpl(const F& func_) : func(func_) {};
            inline FinallyImpl(F&& func_) : func(std::move(func_)) {};
            inline FinallyImpl(FinallyImpl<F>&& other) : func(std::move(other.func)) { other.valid = false; };
            inline ~FinallyImpl() { if (valid) { func(); } };
            void MakeInvalid() {
                valid = false;
            };
        private:
            FinallyImpl(const FinallyImpl<F>& other) = delete;
            FinallyImpl<F>& operator=(const FinallyImpl<F>& other) = delete;
            FinallyImpl<F>& operator=(FinallyImpl<F>&&) = delete;
            F func;
            bool valid = true;
        };

        template <typename F> __forceinline [[nodiscard]] FinallyImpl<F> make_finally(F&& f) { return FinallyImpl<F>(std::forward<F>(f)); };
    };

    #define FINALLY_CONCAT_(a, b) a##b
    #define FINALLY_CONCAT(a, b) FINALLY_CONCAT_(a, b)
    // defer() is a macro to defer a statement until the surrounding scope is closed. Example: 
    // void sayHelloWorld() { defer(printf("world")); printf("hello "); };
    #define defer(x) decltype(auto) FINALLY_CONCAT(defer_, __LINE__) { GL::utilities::make_finally([&] { x; }) }

    namespace detail {
        template <typename T>
        struct is_static_member_function : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) const> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...)> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) const volatile> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) volatile> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...)&> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) const&> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...)&&> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) const&&> : std::false_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) noexcept> : std::true_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) const noexcept> : std::true_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) volatile noexcept> : std::true_type {};

        template <typename R, typename C, typename... Args>
        struct is_static_member_function<R(C::*)(Args...) const volatile noexcept> : std::true_type {};

        template<typename... Param> struct Function_Params {
            typedef std::tuple<Param...> argType;
            static constexpr auto numArgs = std::tuple_size_v<argType>;

            // Specialization to unpack the tuple's internal parameter pack
            template <typename Ret>
            struct to_function_pointer {
                using type = Ret(*)(Param...);
            };
        };

        template<typename Ret, typename Class, typename Params, bool IsMember = false, bool IsMemberObject = false, bool IsObject = false/*, bool IsStatelessObject = false*/>
        struct Function_Signature {
            typedef Params Param_Types;
            typedef Class Class_Type;
            typedef Ret Return_Type;

            // constexpr static const bool is_stateless_object = IsStatelessObject; // e.g. lambda object that does not capture anything
            constexpr static const bool is_object = IsObject; // e.g. lambda object
            constexpr static const bool is_member = IsMember; // e.g. first param MUST be an alive Class type. May be function or parameter.
            constexpr static const bool is_member_object = IsMemberObject; // e.g. first param MUST be an alive Class type. Will be a parameter of the Class.
            constexpr static const bool is_member_function = !is_member_object && is_member; // e.g. first param MUST be an alive Class type. Will be a parameter of the Class.
            constexpr static const bool is_static_member_function = std::is_same_v< Class_Type, void>; // e.g. free function

            template<typename T> constexpr Function_Signature(T&&) noexcept { };
            constexpr Function_Signature() noexcept = default;
        };

        // Free functions
        template<typename Ret, typename... Param>
        Function_Signature(Ret(*f)(Param...))
            ->Function_Signature<Ret, void, Function_Params<Param...>, false, false, false>; // static function

        // no reference specifier
        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile)
            ->Function_Signature<Ret, Class, Function_Params<volatile Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile const)
            ->Function_Signature<Ret, Class, Function_Params<volatile const Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...))
            ->Function_Signature<Ret, Class, Function_Params<Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) const)
            ->Function_Signature<Ret, Class, Function_Params<const Class&, Param...>, true, false, false>; // member function

        // & reference specifier
        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile&)
            ->Function_Signature<Ret, Class, Function_Params<volatile Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile const&)
            ->Function_Signature<Ret, Class, Function_Params<volatile const Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...)&)
            ->Function_Signature<Ret, Class, Function_Params<Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) const&)
            ->Function_Signature<Ret, Class, Function_Params<const Class&, Param...>, true, false, false>; // member function

        // && reference specifier
        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile&&)
            ->Function_Signature<Ret, Class, Function_Params<volatile Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile const&&)
            ->Function_Signature<Ret, Class, Function_Params<volatile const Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...)&&)
            ->Function_Signature<Ret, Class, Function_Params<Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) const&&)
            ->Function_Signature<Ret, Class, Function_Params<const Class&&, Param...>, true, false, false>; // member function

        // Free functions
        template<typename Ret, typename... Param>
        Function_Signature(Ret(*f)(Param...) noexcept)
            ->Function_Signature<Ret, void, Function_Params<Param...>, false, false, false>; // static function

        // no reference specifier
        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile noexcept)
            ->Function_Signature<Ret, Class, Function_Params<volatile Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile const noexcept)
            ->Function_Signature<Ret, Class, Function_Params<volatile const Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) noexcept)
            ->Function_Signature<Ret, Class, Function_Params<Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) const noexcept)
            ->Function_Signature<Ret, Class, Function_Params<const Class&, Param...>, true, false, false>; // member function

        // & reference specifier
        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile& noexcept)
            ->Function_Signature<Ret, Class, Function_Params<volatile Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile const& noexcept)
            ->Function_Signature<Ret, Class, Function_Params<volatile const Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) & noexcept)
            ->Function_Signature<Ret, Class, Function_Params<Class&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) const& noexcept)
            ->Function_Signature<Ret, Class, Function_Params<const Class&, Param...>, true, false, false>; // member function

        // && reference specifier
        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile&& noexcept)
            ->Function_Signature<Ret, Class, Function_Params<volatile Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) volatile const&& noexcept)
            ->Function_Signature<Ret, Class, Function_Params<volatile const Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) && noexcept)
            ->Function_Signature<Ret, Class, Function_Params<Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class, typename... Param>
        Function_Signature(Ret(Class::* f)(Param...) const&& noexcept)
            ->Function_Signature<Ret, Class, Function_Params<const Class&&, Param...>, true, false, false>; // member function

        template<typename Ret, typename Class>
        Function_Signature(Ret Class::* f)
            ->Function_Signature<Ret, Class, Function_Params<Class&>, true, true, false>; // member object

        namespace impl {
            template<typename Ret, typename Class, typename Params, bool IsMember = false, bool IsMemberObject = false, bool IsObject = false/*, bool IsStatelessObject = false*/>
            struct Function_Signature_m1 {
                typedef Params Param_Types;
                typedef Class Class_Type;
                typedef Ret Return_Type;

                // constexpr static const bool is_stateless_object = IsStatelessObject; // e.g. lambda object that does not capture anything
                constexpr static const bool is_object = IsObject; // e.g. lambda object
                constexpr static const bool is_member = IsMember; // e.g. first param MUST be an alive Class type. May be function or parameter.
                constexpr static const bool is_member_object = IsMemberObject; // e.g. first param MUST be an alive Class type. Will be a parameter of the Class.
                constexpr static const bool is_member_function = !is_member_object && is_member; // e.g. first param MUST be an alive Class type. Will be a parameter of the Class.
                constexpr static const bool is_static_member_function = std::is_same_v< Class_Type, void>; // e.g. free function

                template<typename T> constexpr Function_Signature_m1(T&&) noexcept { };
                constexpr Function_Signature_m1() noexcept = default;
            };

            // Free functions
            template<typename Ret, typename... Param>
            Function_Signature_m1(Ret(*f)(Param...))
                ->Function_Signature_m1<Ret, void, Function_Params<Param...>, false, false, false>; // static function

            // no reference specifier
            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile const)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...))
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) const)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            // & reference specifier
            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile const&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...)&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) const&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            // && reference specifier
            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile&&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile const&&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...)&&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) const&&)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            // Free functions
            template<typename Ret, typename... Param>
            Function_Signature_m1(Ret(*f)(Param...) noexcept)
                ->Function_Signature_m1<Ret, void, Function_Params<Param...>, false, false, false>; // static function

            // no reference specifier
            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile const noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) const noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            // & reference specifier
            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile& noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile const& noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) & noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) const& noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            // && reference specifier
            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile&& noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) volatile const&& noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) && noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

            template<typename Ret, typename Class, typename... Param>
            Function_Signature_m1(Ret(Class::* f)(Param...) const&& noexcept)
                ->Function_Signature_m1<Ret, Class, Function_Params<Param...>, true, false, false>; // member function

        }

        // primary template handles types that have no nested ::type member:
        template<class, class = std::void_t<>>
        struct has_call_operator : std::false_type {};

        // specialization recognizes types that do have a nested ::type member:
        template<class T>
        struct has_call_operator<T, std::void_t<decltype(&T::operator())>> : std::true_type {};

        template<typename Func>
        auto function_signature(Func const& f) {
            if constexpr (has_call_operator<Func>::value) {
                return Function_Signature<
                    typename decltype(Function_Signature{ &std::decay_t<Func>::operator() })::Return_Type,
                    void,
                    typename decltype(impl::Function_Signature_m1{ &std::decay_t<Func>::operator() })::Param_Types,
                    false,
                    false,
                    true
                    // , std::is_empty_v<Func>
                > {};
            }
            else {
                return Function_Signature{ f };
            }
        };

        template<typename Obj, typename Param1, typename... Rest>
        Param1 get_first_param(Function_Params<Param1, Rest...>, Obj&& obj) {
            return static_cast<Param1>(std::forward<Obj>(obj));
        };
    }

    namespace parallel {
        namespace impl {
            template<typename T> struct count_arg;
            template<typename R, typename ...Args> struct count_arg<std::function<R(Args...)>> { static constexpr const size_t value = sizeof...(Args); };
            template <typename... Args> constexpr size_t sizeOfParameterPack(Args... Fargs) { return sizeof...(Args); }
            template<typename R> struct function_traits {
                typedef R result_type;
                typedef std::tuple<> arguments;
            };
            template<typename R> struct function_traits<std::function<R(void)>> {
                typedef R result_type;
                typedef std::tuple<> arguments;
            };
            template<typename R, typename... Args> struct function_traits<std::function<R(Args...)>> {
                typedef R result_type;
                typedef std::tuple<Args...> arguments;
            };
        };
    };
};


