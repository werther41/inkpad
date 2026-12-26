#include "core/soak.h"
#include <algorithm>

void soakStart(SoakRecord& r, int64_t now) {
    r = SoakRecord{};
    r.magic = kSoakMagic;
    r.running = 1;
    r.lastSeenAt = now;
}

void soakOnBoot(SoakRecord& r, BootKind kind) {
    if (r.magic != kSoakMagic) {
        r = SoakRecord{};
        return;
    }
    if (r.running) {
        if (kind == BootKind::Crash) r.crashes++;
        else if (kind == BootKind::PowerOn) r.powerLosses++;
        else if (r.expectSleep) r.sleeps++;
    }
    r.expectSleep = 0;
}

// 45 rounds awake shows slow memory loss; 5 rounds that each sleep test restarting.
bool soakShouldSleep(const SoakRecord& r) { return r.rounds % 50 >= 45; }

void soakSeen(SoakRecord& r, int64_t now) {
    const int64_t step = now - r.lastSeenAt;
    if (step > 0 && step <= 300) r.elapsed += static_cast<uint32_t>(step);  // a round takes one to two minutes
    r.lastSeenAt = now;
}

void soakEnd(SoakRecord& r) { r.running = r.expectSleep = 0; }

std::string soakProblem(const SoakRecord& r) {
    if (r.crashes) return std::to_string(r.crashes) + (r.crashes == 1 ? " crash" : " crashes");
    if (r.powerLosses) return "Lost power";
    if (r.sdErrors) return std::to_string(r.sdErrors) + " SD card errors";
    if (r.screenErrors) return std::to_string(r.screenErrors) + " screen errors";
    if (r.chipErrors) return std::to_string(r.chipErrors) + " clock or power chip errors";
    if (r.worstLeak > kLeakLimit) return "Memory loss: " + std::to_string(r.worstLeak / 1024) + " KB";
    if (r.lowestStack && r.lowestStack < kStackLimit) return "A task is nearly out of stack";
    // Home Wi-Fi hiccups now and then; only a pattern counts.
    if (r.wifiErrors > 3 && r.wifiErrors * 50 > r.rounds) return std::to_string(r.wifiErrors) + " Wi-Fi errors";
    return "";
}

SoakVerdict soakVerdict(const SoakRecord& r) {
    if (r.magic != kSoakMagic) return SoakVerdict::NotRun;
    if (!soakProblem(r).empty() && !r.running) return SoakVerdict::Failed;
    if (r.running) return SoakVerdict::Running;
    return r.elapsed >= kSoakTargetSeconds ? SoakVerdict::Passed : SoakVerdict::Stopped;
}

void LeakWatch::sample(uint32_t freeBytes) {
    if (++n_ <= kWarmup) return;
    // Compare the best of each window, so a passing dip does not look like a loss.
    recent_ = recentCount_ ? std::max(recent_, freeBytes) : freeBytes;
    if (++recentCount_ < kWindow) return;
    if (!base_) base_ = recent_;
    else lost_ = std::max<int32_t>(lost_, static_cast<int32_t>(base_) - static_cast<int32_t>(recent_));
    recentCount_ = 0;
}
