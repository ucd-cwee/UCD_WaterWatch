#include "stopwatch.h"
#include "util.h"

#ifdef _WIN32
#include <windows.h>
static long double PCFreq = 0.0;
static long double invPCFreqNS = 0.0;
static long double invPCFreqUS = 0.0;
static long double invPCFreqMS = 0.0;
static long double invPCFreqS = 0.0;
static __int64 CounterStart = 0;
auto StartCounter = [](){
	LARGE_INTEGER li; std::memset(&li, 0, sizeof(li));
	while (!QueryPerformanceFrequency(&li)) {}
	PCFreq = long double(li.QuadPart) / 1'000'000'000.0l;
	invPCFreqNS = 1.0 / PCFreq;
	invPCFreqUS = invPCFreqNS / 1'000.0l;
	invPCFreqMS = invPCFreqNS / 1'000'000.0l;
	invPCFreqS =  invPCFreqNS / 1'000'000'000.0l;
	//QueryPerformanceCounter(&li);
	CounterStart = li.QuadPart;
	return true;
}();
#endif

namespace GL {
	namespace clock {
		long long s() noexcept {
#ifdef _WIN32
			LARGE_INTEGER li{ 0ll };
			while (!QueryPerformanceCounter(&li)) {}
			return static_cast<long long>(static_cast<long double>(li.QuadPart - CounterStart) * invPCFreqS);
#else
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::high_resolution_clock::now().time_since_epoch()).count();
#endif
		};
		long long ms() noexcept {
#ifdef _WIN32
			LARGE_INTEGER li{ 0ll };
			while (!QueryPerformanceCounter(&li)) {}
			return static_cast<long long>(static_cast<long double>(li.QuadPart - CounterStart) * invPCFreqMS);
#else
			return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::high_resolution_clock::now().time_since_epoch()).count();
#endif
		};
		long long us() noexcept {
#ifdef _WIN32
			LARGE_INTEGER li{ 0ll };
			while (!QueryPerformanceCounter(&li)) {}
			return static_cast<long long>(static_cast<long double>(li.QuadPart - CounterStart) * invPCFreqUS);
#else
			return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::high_resolution_clock::now().time_since_epoch()).count();
#endif
		};
		long long ns() noexcept {
#ifdef _WIN32
			LARGE_INTEGER li{ 0ll };
			while (!QueryPerformanceCounter(&li)) {}
			return static_cast<long long>(static_cast<long double>(li.QuadPart - CounterStart) * invPCFreqNS);
#else
			return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::high_resolution_clock::now().time_since_epoch()).count();
#endif
		};
	};
	long long stopwatch::reset() noexcept {
		(void)GL::interlocked::exchange(t0, clock::ns());
		return t0;
	};
	long double stopwatch::stop() noexcept {
		GL::interlocked::exchange(t1, clock::ns());
		if (t0 >= t1)
			return 0.0l;
		else
			return static_cast<long double>(t1 - t0) / 1000000000.0;
	};
	long double stopwatch::check() const noexcept {
		long long c = clock::ns();
		if (t0 >= c) return 0.0l;
		else return static_cast<long double>(c - t0) / 1000000000.0;
	};
};