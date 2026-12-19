// SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
// Copyright (c) 2025-2026 ZerGint. Noncommercial use only: see LICENSING.md.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class NetworkInterface;

namespace CustomOtaPolicy {

// Which version the manifest may offer relative to the running one.
enum class VersionRule : uint8_t {
    kNewer = 0,        // a normal update: strictly newer
    kSameOrNewer = 1,  // a language change: the same version or newer
};

enum class CheckResult : uint8_t {
    kNotChecked = 0,
    kAvailable,   // a build that may be installed
    kUpToDate,    // this language: nothing newer
    kOlder,       // another language: its build is older than the installed one
    kNoBuild,     // the manifest has no build for this language yet
    kFailed,      // network, size or format error
};

struct StableUpdateMetadata {
    bool update_available = false;
    bool language_change = false;
    CheckResult result = CheckResult::kNotChecked;
    char version[32] = {};
    uint32_t size = 0;
    char sha256[65] = {};
    char url[256] = {};
    char board[32] = {};
    char chip[16] = {};
    char language[8] = {};  // manifest variant key, e.g. "RU"
    // What is new, from the optional "notes" of the variant (plain text, lines
    // split by '\n'); empty when the manifest has none. Cut at a whole character.
    char notes[1024] = {};
};

bool IsStrictStableVersion(const char* version);
bool ShouldCheckForUpdates(const char* current_version);
// Board identity the update channel and staged images must match.
const char* CompiledBoardType();
// Language of this build as the manifest variant key ("ru-RU" -> "RU").
const char* LanguageKey();
bool IsValidRemoteStableVersion(const char* version);
int CompareStableVersions(const char* left, const char* right);
bool VersionAllowed(const char* current, const char* offered, VersionRule rule);

// Downloads and verifies the build of `language` into /sdcard/update.
bool StageStableUpdateOnNetwork(NetworkInterface* network, const char* language, VersionRule rule);
bool ClearUpdateDirectory();
// A newer build in this build's language.
CheckResult CheckForStableUpdate();
// A build in another language (the same version or newer).
CheckResult CheckLanguageBuild(const char* language);
bool IsUpdateAvailable();
const StableUpdateMetadata& GetStableUpdateMetadata();
// What is new since the installed version, section by section, after a check
// that found an update; the notes of the offered version when the history of
// changes could not be loaded.
std::string GetUpdateChanges();
bool RequestFirmwareInstall();
void ReportStagedUpdate();
// Removes staged firmware and metadata only after the new app has been
// validated and marked boot-valid.
bool CleanupStagedFiles();
// Installs the already verified SD staged image into the ESP-IDF selected
// inactive OTA partition.  This function never changes the boot partition
// until all staged-image checks and esp_ota_end() have succeeded.
bool InstallStagedUpdate(const char* language, VersionRule rule);

}  // namespace CustomOtaPolicy
