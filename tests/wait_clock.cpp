#include "../src/WaitClockRules.h"
#include <cassert>
#include <iostream>
using namespace TS::WaitClock;

double Stamp(Calendar c) { return Encode(c).value(); }
Calendar At(double h) { return Decode(h).value(); }
bool Near(double a, double b) { return std::abs(a - b) < 0.00002; }

int main()
{
	const double start = Stamp({201, 11, 31, 22});
	using namespace std::chrono_literals;
	ServerProof proof;
	const auto now = ServerProof::Clock::time_point{} + 60s;
	assert(!proof.Live(true, now));  // a stale nonzero connection ID
	proof.Begin(101, now);
	assert(!proof.Confirm(102, now + 1s));
	assert(!proof.Live(true, now + 1s));
	assert(proof.Confirm(101, now + 1s));
	assert(proof.Live(true, now + 1s));
	assert(!proof.Live(false, now + 1s));
	assert(!proof.Confirm(101, now + 2s));  // duplicate must not renew proof
	assert(!proof.Live(true, now + 7s));
	proof.Begin(103, now + 7s);
	assert(!proof.Confirm(103, now + 13s));  // delayed reply
	proof.Begin(104, now + 14s);
	assert(proof.Confirm(104, now + 15s));
	proof.Reset();
	assert(!proof.Live(true, now + 15s));
	assert(!proof.Confirm(104, now + 15s));
	Overlay c;
	// Saved wait offset must not affect a standalone save at all.
	for (int i = 0; i < 1000; ++i)
		assert(!c.Update(At(start + i * .0001), 4, false));
	// The actual server's raw clock changes on every update.
	for (int i = 0; i < 1000; ++i) {
		const double raw = start + i * .0001;
		const auto shown = c.Update(At(raw), 4, true).value();
		assert(Near(Stamp(shown), raw + 4));
		assert(shown.year == 202 && shown.month == 0 && shown.day == 1);
	}
	// The original regression: even if connection status remains briefly stale,
	// normal local time ticks on the already adjusted clock cannot add four
	// hours every frame.
	double shown = start + .0999 + 4;
	for (int i = 0; i < 10000; ++i) {
		const double expected = shown + .0002;
		shown = Stamp(c.Update(At(expected), 4, true).value());
		assert(Near(shown, expected));
	}
	assert(!c.Update(At(shown), 4, false));
	// Rejoin: a new server base receives the offset exactly once.
	assert(Near(Stamp(c.Update(At(start), 4, true).value()), start + 4));
	assert(Near(Stamp(c.Update(At(start), 4, true).value()), start + 4));
	// A whole-day wait, including repeated identical hours.
	c.Reset();
	for (int i = 0; i < 10; ++i) {
		auto date = c.Update(At(start), 24, true).value();
		assert(Near(Stamp(date), start + 24));
	}
	// Wait animation increases the offset, not the date repeatedly.
	c.Reset();
	shown = start;
	for (int i = 0; i <= 240; ++i) {
		double offset = i / 10.0;
		shown = Stamp(c.Update(At(shown), offset, true).value());
		assert(Near(shown, start + offset));
	}
	// Multiple waits while the server keeps refreshing its raw clock.
	c.Reset();
	for (int i = 0; i <= 480; ++i) {
		double raw = start + i * .0001;
		double offset = i / 10.0;
		assert(Near(Stamp(c.Update(At(raw), offset, true).value()), raw + offset));
	}
	// Invalid dates and corrupt data do not write anything.
	assert(!c.Update({201, 1, 30, 12}, 4, true));
	assert(!c.Update(At(start), -4, true));
	assert(!c.Update(At(start), NAN, true));
	assert(!c.Update(At(start), 1e99, true));
	for (int m = 0; m < 12; ++m) {
		const auto end = Stamp({201, static_cast<float>(m), static_cast<float>(kDaysIn[m]), 23.5f});
		const auto next = At(end + 1.0);
		assert(next.day == 1 && next.hour == .5f && next.month == (m + 1) % 12);
	}
	std::cout << "wait clock tests passed\n";
}
