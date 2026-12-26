#pragma once
#include <cstdint>
#include <string>

// The 24-hour stability test. This part only decides and counts; the device part does the work.
constexpr uint32_t kSoakMagic = 0x494E4B31;  // "INK1"
constexpr uint32_t kSoakTargetSeconds = 24 * 60 * 60;

struct SoakRecord {  // stored in flash after every round, so keep it plain
    uint32_t magic = 0;
    uint32_t running = 0;
    uint32_t expectSleep = 0;  // set just before a planned sleep, so a crash is not mistaken for one
    int64_t lastSeenAt = 0;    // seconds, from the clock chip
    uint32_t elapsed = 0;      // seconds tested so far
    uint32_t rounds = 0, sleeps = 0;
    uint32_t crashes = 0, powerLosses = 0;
    uint32_t sdErrors = 0, wifiErrors = 0, screenErrors = 0, chipErrors = 0;
    uint32_t minFreeInternal = 0;  // bytes; 0 = not measured yet
    int32_t worstLeak = 0;         // most memory lost within one awake stretch, bytes
    uint32_t lowestStack = 0;      // bytes left in the fullest task stack; 0 = not measured
};

enum class SoakVerdict { NotRun, Running, Passed, Failed, Stopped };
enum class BootKind { PlannedWake, Crash, PowerOn };

void soakStart(SoakRecord& r, int64_t now);
void soakOnBoot(SoakRecord& r, BootKind kind);
// Adds the time since the last call. Clock corrections and time spent switched off do not count.
void soakSeen(SoakRecord& r, int64_t now);
void soakEnd(SoakRecord& r);
// True when this round should end in a deep sleep and restart.
bool soakShouldSleep(const SoakRecord& r);
SoakVerdict soakVerdict(const SoakRecord& r);
std::string soakProblem(const SoakRecord& r);  // empty when nothing is wrong

// Watches free memory within one awake stretch, ignoring the first rounds while things settle.
class LeakWatch {
public:
    void sample(uint32_t freeBytes);
    int32_t lost() const { return lost_; }

private:
    static constexpr int kWarmup = 5, kWindow = 5;
    int n_ = 0;
    uint32_t base_ = 0, recent_ = 0;
    int recentCount_ = 0;
    int32_t lost_ = 0;
};
constexpr int32_t kLeakLimit = 4096;
constexpr uint32_t kStackLimit = 512;
