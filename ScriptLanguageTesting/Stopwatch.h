#pragma once
#include <string>
#include <iostream>

namespace GL {
	/// <summary>
	/// Utility namespace with support for getting the current time since boot from the computer.
	/// </summary>
	namespace clock {		
		/// <summary>
		/// seconds since computer boot
		/// </summary>
		/// <returns>long long</returns>
		long long s() noexcept; 
		/// <summary>
		/// milliseconds since computer boot
		/// </summary>
		/// <returns>long long</returns>
		long long ms() noexcept; 
		/// <summary>
		/// microseconds since computer boot
		/// </summary>
		/// <returns>long long</returns>
		long long us() noexcept; 
		/// <summary>
		/// nanoseconds since computer boot
		/// </summary>
		/// <returns>long long</returns>
		long long ns() noexcept; 
	};
	
	/// <summary>
	/// Utility class to support timing of activities in real-time.
	/// </summary>
	class stopwatch {
	public:
		stopwatch() noexcept : t0{ clock::ns() }, t1{ 0 } {};
		stopwatch(stopwatch const& rhs) noexcept : t0{ rhs.t0 }, t1{ rhs.t1 } {};
		stopwatch(stopwatch && rhs) noexcept : t0{ rhs.t0 }, t1{ rhs.t1 } {};
		stopwatch& operator=(stopwatch const& rhs) noexcept {
			t0 = rhs.t0;
			t1 = rhs.t1;
			return *this;
		};
		stopwatch& operator=(stopwatch && rhs) noexcept {
			t0 = rhs.t0;
			t1 = rhs.t1;
			return *this;
		};
		~stopwatch() noexcept {
			t0 = 0;
			t1 = 0;
		};

		/// <summary>
		/// resets the timer to start "now"
		/// </summary>
		/// <returns>the current time since boot, in nanoseconds</returns>
		long long reset() noexcept;
		/// <summary>
		/// stops the timer and returns the time passed since the last reset.
		/// </summary>
		/// <returns>the time passed since the timer started, in seconds</returns>
		long double stop() noexcept;
		/// <summary>
		/// does not stop the timer, but does return the time passed since the last reset.
		/// </summary>
		/// <returns>the time passed since the timer started, in seconds</returns>
		long double check() const noexcept;

		static auto debug_timer() {
			class wrapper {
			private:
				long long startTime;

			public:
				wrapper() : startTime{ clock::ns() } {};
				wrapper(wrapper const&) = delete;
				wrapper(wrapper&&) = delete;
				wrapper& operator=(wrapper const&) = delete;
				wrapper& operator=(wrapper&&) = delete;
				~wrapper() {
					startTime -= clock::ns();
					startTime *= -1ll;
					if (startTime >= 3000) {
						auto stopTime = static_cast<long double>(startTime) / 1'000'000'000.0;
						std::string to_print = std::to_string(stopTime) + " s\n";
						std::cout << to_print;
					}
				};
				constexpr operator bool() const { return true; };
			};
			return wrapper();
		};

		template <size_t N> static auto debug_timer(const char(&additional_message_content)[N]) {
			class wrapper {
			private:
				long long startTime;
				const char(&additional_message)[N];

			public:
				wrapper(const char(&additional_message_content)[N]) : startTime{ clock::ns() }, additional_message{ additional_message_content } {};
				wrapper(wrapper const&) = delete;
				wrapper(wrapper&&) = delete;
				wrapper& operator=(wrapper const&) = delete;
				wrapper& operator=(wrapper&&) = delete;
				~wrapper() {
					startTime -= clock::ns();
					startTime *= -1ll;
					if (startTime >= 3000) {
						auto stopTime = static_cast<long double>(startTime) / 1'000'000'000.0;
						if constexpr (N == 0) {
							std::string to_print = std::to_string(stopTime) + " s\n";
							std::cout << to_print;
						}
						else {
							std::string to_print = std::string(additional_message) + ": " + std::to_string(stopTime) + " s\n";
							std::cout << to_print;
						}
					}
				};
				constexpr operator bool() const { return true; };
			};
			return wrapper(additional_message_content);
		};

		template<typename T> static auto debug_timer(T const& additional_message_content) {
			class wrapper {
			private:
				long long startTime;
				std::string additional_message;

			public:
				wrapper(T const& additional_message_content) : startTime{ clock::ns() }, additional_message{ std::to_string(additional_message_content) } {};
				wrapper(wrapper const&) = delete;
				wrapper(wrapper &&) = delete;
				wrapper& operator=(wrapper const&) = delete;
				wrapper& operator=(wrapper&&) = delete;
				~wrapper() {
					startTime -= clock::ns();
					startTime *= -1ll;
					if (startTime >= 3000) {
						auto stopTime = static_cast<long double>(startTime) / 1'000'000'000.0;
						if (additional_message.empty()) {
							std::string to_print = std::to_string(stopTime) + " s\n";
							std::cout << to_print;
						}
						else {
							std::string to_print = additional_message + ": " + std::to_string(stopTime) + " s\n";
							std::cout << to_print;
						}
					}
				};
				constexpr operator bool() const { return true; };
			};
			return wrapper(additional_message_content);
		};

	private:
		long long t0;
		long long t1;
	};
};