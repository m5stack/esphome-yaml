// SPDX-License-Identifier: MIT
#include "app_launcher.h"
#include "dashboard.h"
void AppLauncher::onLauncherCreate() { open(); }
void AppLauncher::onLauncherOpen() { dashboard::resume(); }
void AppLauncher::onLauncherRunning() {
    const char* stock = dashboard::update();
    if (!stock) return;
    for (const auto& app : getAppProps()) {
        if (app.info.name == stock) { openApp(app.appID); return; }
    }
}
void AppLauncher::onLauncherClose() { dashboard::suspend(); }
