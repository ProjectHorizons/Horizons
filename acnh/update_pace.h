// How many game updates a drawn frame runs above 30 a second, which rate the machine holds, and what k updates for one
// need besides smaller steps (fps.cpp). No OS calls here: tests/nvn/pacing_test.cpp.
#pragma once
#include <algorithm>
#include <cstdint>

namespace nx {

// The updates real time owes. Frames are paced by the display or by the measured tick, updates by the clock, and the
// two drift: while a frame owes less than two updates it runs one, and what is left over is let go slowly (the game
// follows the display: 0.1% slow at 59.94 Hz, as at 30). Rounded at one threshold instead, the drift crossed it every
// few seconds and frames ran 0 and 2 updates in turn until it had passed.
class UpdateClock {
public:
    // More would not help: a hidden update costs most of the time it makes up for. What is still owed is dropped (at
    // 120, under 60 frames a second), until HeldRate below has gone down to a rate the frames can keep up with.
    static constexpr int kMostUpdates = 2;

    void restart() { last_ = 0, owed_ = 0; }

    int frame(uint64_t now, int64_t period) {
        owed_ += last_ ? int64_t(now - last_) : period;
        last_ = now;
        const int n = owed_ <= 0 ? 0 : owed_ < 2 * period ? 1 : 2;
        owed_ -= n * period;
        if (owed_ >= period) owed_ = 0;
        owed_ -= owed_ / 64;
        return n;
    }
    void not_run(int updates, int64_t period) { owed_ += updates * period; }

private:
    uint64_t last_ = 0;
    int64_t owed_ = 0;
};

// The rate (updates per 1/30 s, up to the one asked for) the machine can draw. One that draws no more frames than the
// rate below would show gains nothing from this one and pays for its extra updates, which slow the frames further
// (120 asked for: 28 frames a second where 60 held): it goes down one rate. Up again as a trial, each failed one
// making the next wait twice as long.
class HeldRate {
public:
    void restart() { *this = {}; }

    // Once per drawn frame: the time, the k asked for, and the longest of the frame's halves that run side by side
    // (one update, the replay). The k to run at.
    uint32_t frame(uint64_t now, uint32_t asked, uint64_t work_ns) {
        if (asked != asked_) restart(), asked_ = most_ = asked;
        if (!from_) from_ = now;
        frames_++, work_ += work_ns;
        const uint64_t took = now - from_;
        if (took < kWindow) return most_;
        const double fps = double(frames_) * 1e9 / double(took);
        const uint64_t work = work_ / frames_;
        from_ = now, frames_ = 0, work_ = 0;
        if (took > 2 * kWindow) return most_;  // a pause says nothing
        slow_ = fps < kLoading ? slow_ + 1 : 0;
        if (slow_ > 0 && slow_ <= kLongLoad) return most_;  // nor does a load, unless it is no load after all
        if (most_ > 1 && fps <= 30.0 * (most_ - 1)) {
            const bool trial = raised_ && now - raised_ < kTrial;
            if (++bad_ < kBad && !trial) return most_;
            bad_ = 0, most_--;
            // an update alone (or the replay) takes longer than a frame of the next one down: no use in trying it
            while (most_ > 1 && work * 30 * (most_ - 1) >= kSecond) most_--;
            wait_ = trial ? std::min(wait_ * 2, kLastWait) : kFirstWait;
            up_at_ = now + wait_;
            return most_;
        }
        bad_ = 0;
        if (most_ < asked_ && now >= up_at_ && work * 10 < 9 * (1'000'000'000ull / (30 * (most_ + 1))))
            most_++, raised_ = now, up_at_ = now + kTrial;
        return most_;
    }

private:
    static constexpr uint64_t kSecond = 1'000'000'000, kWindow = kSecond, kTrial = 10 * kSecond;
    static constexpr uint64_t kFirstWait = 20 * kSecond, kLastWait = 640 * kSecond;
    static constexpr int kBad = 3;          // windows in a row
    static constexpr double kLoading = 15;  // frames a second
    static constexpr int kLongLoad = 10;    // windows in a row
    uint32_t asked_ = 0, most_ = 1;
    uint64_t from_ = 0, frames_ = 0, work_ = 0;
    int bad_ = 0, slow_ = 0;
    uint64_t raised_ = 0, up_at_ = 0, wait_ = kFirstWait;
};

// Motion made of k steps where the console makes one.

// A jump or throw planned to land after n console steps (its first speed: (distance - sum) / n, sum = what gravity adds
// up to, g taken off before each step: -g n(n+1)/2) runs k n steps of 1/k. Its steps then add up to another sum:
// with this one it lands where and when it does on the console. sign: -1 where the speed gravity has changed moves it,
// +1 where the speed before that does.
inline float planned_sum(float sum, float n, uint32_t k, float sign) {
    return k == 1 ? sum : sum * (1 + sign * float(k - 1) / (float(k) * (n + 1)));
}
// The same for a fall no faster than `most` (0 or more: no limit), added up as its k n steps will
inline float planned_fall(float sum, float n, uint32_t k, float gravity, float most) {
    if (k == 1) return sum;
    double speed = 0, all = 0;
    for (int i = int(n) * int(k); i > 0; i--) {
        speed -= double(gravity) / k;
        if (most < 0) speed = std::max(speed, double(most));
        all += speed / k;
    }
    return float(all);
}
// A count stepped by 1/k toward a length the game compares it with for equality: steps of 1/3 never add up to it, and
// one made at another rate may have passed it
inline float reached(float count, float length, uint32_t k) {
    return k > 1 && count > length - 0.5f / float(k) ? length : count;
}

// A count of the updates that have run, at `was` for each 1/30 s, now that k do: the events at n console updates (at
// k n of these) it had passed stay passed and the others are still to come. One compared for equality would be missed
// where the rate changes, or come twice.
inline uint32_t recounted(uint32_t count, uint32_t was, uint32_t k) {
    return uint32_t((uint64_t(count) * k + was - 1) / was);
}

// The updates an animation state has run, its first left out as the console does, which time its sounds and effects:
// kept in 1/12 of a console update (whole for every k), that first one included, so that it never goes back when k
// changes: a trigger would come again
constexpr uint32_t kStateCountUnits = 12;
inline uint32_t state_count_next(uint32_t count, uint32_t k) {
    const uint32_t update = kStateCountUnits / k;
    return (count ? count : update) + update;
}
inline uint32_t state_count_frame(uint32_t count) { return std::max(count / kStateCountUnits, 1u) - 1; }

}  // namespace nx
