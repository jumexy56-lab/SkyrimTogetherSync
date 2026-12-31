#pragma once

// Pure calendar/offset logic. No Skyrim, SKSE or network dependencies.
#include <array>
#include <cmath>
#include <chrono>
#include <cstdint>
#include <optional>

namespace TS::WaitClock
{
	inline constexpr std::array<int, 12> kDaysIn{ 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	inline constexpr double kYearHours = 365.0 * 24.0;
	// Reject corrupt/non-finite save or network data; still allow a century of waits.
	inline constexpr double kMaxOffset = 100.0 * kYearHours;
	inline bool ValidOffset(double hours)
	{
		return std::isfinite(hours) && hours >= 0.0 && hours <= kMaxOffset;
	}

	struct Calendar
	{
		float year, month, day, hour;
	};

	inline std::optional<double> Encode(Calendar date)
	{
		if (!std::isfinite(date.year) || date.year < 0 || date.year >= 100000 ||
		    std::floor(date.year) != date.year || !std::isfinite(date.month) ||
		    date.month < 0 || date.month >= 12 || std::floor(date.month) != date.month ||
		    !std::isfinite(date.day) || std::floor(date.day) != date.day ||
		    date.day < 1 || date.day > kDaysIn[static_cast<int>(date.month)] ||
		    !std::isfinite(date.hour) || date.hour < 0 || date.hour >= 24) {
			return std::nullopt;
		}
		int days = static_cast<int>(date.day) - 1;
		for (int m = 0; m < static_cast<int>(date.month); ++m) {
			days += kDaysIn[m];
		}
		return date.year * kYearHours + days * 24.0 + date.hour;
	}

	inline std::optional<Calendar> Decode(double hours)
	{
		if (!std::isfinite(hours) || hours < 0 || hours >= 100000.0 * kYearHours) {
			return std::nullopt;
		}
		const auto wholeDays = static_cast<std::int64_t>(std::floor(hours / 24.0));
		int day = static_cast<int>(wholeDays % 365);
		int month = 0;
		while (day >= kDaysIn[month]) {
			day -= kDaysIn[month++];
		}
		// Avoid converting a value just below midnight into float 24.0.
		float hour = static_cast<float>(hours - wholeDays * 24.0);
		if (hour >= 24.0f) {
			hour = std::nextafter(24.0f, 0.0f);
		}
		return Calendar{ static_cast<float>(wholeDays / 365), static_cast<float>(month),
			static_cast<float>(day + 1), hour };
	}

	// A nonzero connection ID alone doesn't prove the relay is reachable.
	// An outstanding nonce is consumed once and expires, as does its proof.
	class ServerProof
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr auto Lifetime = std::chrono::seconds(6);

		void Reset() { _nonce = 0; _sent = {}; _confirmed.reset(); }
		void Begin(std::uint64_t nonce, Clock::time_point now) { _nonce = nonce; _sent = now; }
		bool Confirm(std::uint64_t nonce, Clock::time_point now)
		{
			if (!_nonce || nonce != _nonce || now < _sent || now - _sent >= Lifetime) {
				return false;
			}
			_nonce = 0;
			_confirmed = now;
			return true;
		}
		bool Live(bool link, Clock::time_point now) const
		{
			return link && _confirmed && now >= *_confirmed && now - *_confirmed < Lifetime;
		}

	private:
		std::uint64_t _nonce{ 0 };
		Clock::time_point _sent{};
		std::optional<Clock::time_point> _confirmed;
	};

	// Predictions use a full date, not just the hour. In particular 24 hours of
	// offset must not look like zero. A local tick on our previously displayed
	// clock is not new server time: only the *change* in offset may be applied.
	class Overlay
	{
	public:
		void Reset() { _raw.reset(); _written.reset(); _applied = 0.0; }

		std::optional<Calendar> Update(Calendar observed, double offset, bool live,
			std::optional<double> beforeNativeUpdate = std::nullopt)
		{
			if (!live) {
				Reset();
				return std::nullopt;
			}
			const auto seen = Encode(observed);
			if (!seen || !ValidOffset(offset)) {
				return std::nullopt;
			}

			double raw = *seen;
			if (_raw && _written) {
				const double rawDistance = std::abs(*seen - *_raw);
				const double shownDistance = std::abs(*seen - *_written);
				// A normal tick, paused clock, or locally advanced clock. Ties
				// favour the already-adjusted value; never add a whole offset
				// merely because the least significant bits of an hour changed.
				constexpr double kOrdinaryTick = 0.10;
				const bool nativeJump = beforeNativeUpdate &&
					std::abs(*seen - *beforeNativeUpdate) > kOrdinaryTick;
				if (shownDistance <= rawDistance &&
				    (shownDistance <= kOrdinaryTick || !nativeJump)) {
					raw = *seen - _applied;
				}
			}
			const auto result = Decode(raw + offset);
			if (!result) {
				return std::nullopt;
			}
			const auto written = Encode(*result);
			if (!written) {
				return std::nullopt;
			}
			_raw = raw;
			_written = *written;
			_applied = *written - raw;
			return result;
		}

	private:
		std::optional<double> _raw;
		std::optional<double> _written;
		double _applied{ 0.0 };
	};
}
