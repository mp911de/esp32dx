#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace loop {
enum class Result : uint8_t { done, pending, error };

enum class Outcome : uint8_t { error, timeout, cancelled };

using Value = void*;

inline constexpr size_t capture_bytes = 16;
inline constexpr size_t scheduled_capacity = 32;

template <typename Sig>
class Callable;

template <typename R, typename... Args>
class Callable<R(Args...)> {
   public:
	Callable() = default;

	template <typename F>
		requires(!std::is_same_v<std::decay_t<F>, Callable>)
	Callable(F f)
		: invoke_([](const void* s, Args... a) -> R {
			  std::array<unsigned char, sizeof(F)> capture{};
			  std::memcpy(capture.data(), s, sizeof(F));
			  return std::bit_cast<F>(capture)(a...);
		  }) {
		static_assert(sizeof(F) <= capture_bytes, "capture too large");
		static_assert(std::is_trivially_copyable_v<F>,
					  "capture must be trivially copyable");
		std::memcpy(storage_, static_cast<const void*>(&f), sizeof f);
	}

	explicit operator bool() const { return invoke_ != nullptr; }
	R operator()(Args... a) const { return invoke_(storage_, a...); }

   private:
	unsigned char storage_[capture_bytes]{};
	R (*invoke_)(const void*, Args...) = nullptr;
};

struct Handle {
	uint32_t generation = 0;
	uint16_t slot = UINT16_MAX;

	bool valid() const { return slot != UINT16_MAX; }
};

using Action = Callable<Result(Handle, Value&)>;
using SuccessListener = Callable<void(Value)>;
using ErrorListener = Callable<void(Outcome)>;

inline constexpr uint32_t no_timeout = 0;

struct Task {
	const char* name{};
	Action action;
	uint32_t timeout_ms = no_timeout;
};

static_assert(std::is_trivially_copyable_v<Task>);

void start();

Handle submit(const Task& task, SuccessListener on_success = {},
			  ErrorListener on_error = {});
Handle schedule(uint32_t delay_ms, const Task& task,
				SuccessListener on_success = {}, ErrorListener on_error = {});
struct PeriodicTask {
	const char* name{};
	Action action;
};
Handle schedule_periodic(uint32_t period_ms, const PeriodicTask& task,
						 ErrorListener on_error = {});

bool postpone(Handle handle, uint32_t delay_ms);

bool cancel(Handle handle);
bool complete(Handle handle, Value value);
bool fail(Handle handle, Outcome outcome);
bool pending(Handle handle);
}
