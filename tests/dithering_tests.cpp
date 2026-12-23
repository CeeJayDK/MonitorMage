#include "dither_trial.h"
#include "output_depth.h"
#include <iostream>

struct Fake
{
	dither::Reading value { 0x10018, { 1, 2, 3 }, 7, 31 };
	unsigned writes = 0;
	dither::Reading Read() { return value; }
	void Write(dither::Mode mode) { ++writes; value.mode = mode; }
};

int main()
{
	using namespace dither;
	for (const int width : { 640, 1365, 3840 })
	{
		for (int other : { -1, 3 })
		{
			Trial trial(2, other, 0x1ffff, false);
			const auto controls = trial.Controls(width, 90);
			if (controls.count != (other < 0 ? 12 : 5) || controls.Hit({ 1, 1 })) return 91;
			for (int i = 0; i < controls.count; ++i)
			{
				const auto& b = controls.items[i];
				const auto& r = b.bounds;
				if (controls.Hit({ (r.left + r.right) / 2, (r.top + r.bottom) / 2 }) != b.key) return 92;
			}
			if (controls.items[controls.count - 2].key != VK_RETURN ||
			    controls.items[controls.count - 1].key != VK_ESCAPE) return 93;
		}
	}
	depth::Signal original;
	original.bpc = 2;
	original.policy = 1;
	original.colorimetry = 8;
	for (UINT choice = 0; choice <= 5; ++choice)
	{
		const auto wanted = depth::Request(original, choice);
		if (wanted.command != 3 || wanted.policy != (choice == 0) || wanted.bpc != choice ||
		    wanted.colorimetry != 8 || depth::Matches(original, wanted) != (choice == 0)) return 50;
		auto actual = wanted;
		if (!choice) actual.bpc = 3;
		if (!depth::Matches(actual, wanted)) return 51;
		actual.range = 1;
		if (depth::Matches(actual, wanted)) return 52;
	}
	if (depth::Valid({}) || depth::bits[5] != 16) return 53;
	struct FakeDisplay
	{
		depth::Signal signal;
		int writes = 0;
		bool disconnected = false;
		depth::Signal Read() const
		{
			if (!signal.bpc) throw std::runtime_error("Signal lost");
			return signal;
		}
		void Apply(depth::Signal target)
		{
			if (disconnected) throw std::runtime_error("Display changed");
			++writes;
			signal = target;
		}
	} display;
	const auto no_wait = [](int) {};
	if (!depth::Restore(display, original, no_wait) || display.writes != 1) return 54;
	if (!depth::Restore(display, original, no_wait) || display.writes != 1) return 55;
	display.signal = depth::Request(original, 3);
	display.disconnected = true;
	if (depth::Restore(display, original, no_wait) || display.writes != 1) return 56;
	display.disconnected = false;
	if (!depth::Restore(display, original, no_wait) || display.writes != 2) return 57;
	if (ModeIndex({ 1, 3, 0 }) != -1 || ModeIndex({ 2, 1, 4 }) != 1) return 94;
	if (CurrentStatus(1, { true, 2 }, true) != L"Current: Disabled  (differs from Mode)" ||
	    CurrentStatus(2, { true, 2 }, false) != L"Current: 8-bit temporal  (paused)" ||
	    CurrentStatus(0, { false, 1 }, true) != L"Current: Driver auto  (correction off)") return 95;
	Fake fake;
	const auto initial = fake.value.mode;
	const auto mask = Supported(fake.Read());
	if (mask != 0x1ffff || !Same(Value(DEFAULT_MODE), { 1, 1, 4 })) return 1;
	for (int i = 0; i < MODE_COUNT; ++i)
	{
		for (int j = 0; j < i; ++j)
			if (Same(Value(i), Value(j))) return 2;
		if (ModeIndex(Value(i)) != i) return 96;
		Session session;
		if (!session.Apply(fake, i) || !Same(fake.value.mode, Value(i))) return 3;
		const unsigned writes = fake.writes;
		if (!session.Apply(fake, i) || fake.writes != writes) return 4;
		session.Restore(fake);
		if (!Same(fake.value.mode, initial) || session.owned) return 5;
	}
	Session main, preview;
	main.Apply(fake, 2);
	preview.Apply(fake, 1);
	preview.Apply(fake, 0);
	preview.Restore(fake);
	if (!Same(fake.value.mode, Value(2))) return 6;
	main.Restore(fake);
	if (!Same(fake.value.mode, initial)) return 7;
	main.Apply(fake, 3);
	fake.value.mode = Value(1);
	main.Restore(fake);
	if (!Same(fake.value.mode, Value(1))) return 8;
	for (bool swap : { false, true })
	{
		Trial trial(2, 7, mask, swap);
		if (trial.Title() != L"A" || trial.Current() != (swap ? 7 : 2)) return 9;
		if (trial.Choose('D') || !trial.Choose('B') || trial.Title() != L"B") return 10;
		trial.revealed = true;
		if (trial.Title().find(Label(trial.Current())) == std::wstring::npos) return 11;
	}
	Trial labeled(2, -1, mask, false);
	if (!labeled.Choose('4') || labeled.Current() != 5 || !labeled.Choose('T') || labeled.Current() != 2) return 12;
	if (!labeled.Choose('T') || labeled.Current() != 5 || !labeled.Choose('D') || labeled.Current() != 10) return 13;
	Trial ten(7, -1, mask, false);
	if (!ten.Choose('T') || ten.Current() != 8 || !ten.Choose('T') || ten.Current() != 7) return 15;
	main.Apply(fake, 2);
	fake.value.mode = Value(7);
	if (main.Apply(fake, 3) || main.owned || !Same(fake.value.mode, Value(7))) return 16;
	fake.value.bits_caps = 2;
	fake.value.mode_caps = 16;
	Trial limited(2, -1, Supported(fake.Read()), false);
	if (limited.Choose('D') || limited.Choose('4') || !limited.Choose(VK_SPACE) || limited.Current() != 0) return 14;
	return 0;
}
