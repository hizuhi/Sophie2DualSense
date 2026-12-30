#pragma once
#include <atomic>
#include "engine.h"

namespace s2ds {

void InstallGameHooks(HapticsEngine& engine, std::atomic<bool>& shuttingDown);
void UninstallGameHooks();

} // namespace s2ds
