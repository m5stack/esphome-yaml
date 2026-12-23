// SPDX-License-Identifier: MIT
#pragma once
#include <mooncake.h>
#include <mooncake_templates.h>
class AppLauncher : public mooncake::templates::AppLauncherBase {
public:
    void onLauncherCreate() override;
    void onLauncherOpen() override;
    void onLauncherRunning() override;
    void onLauncherClose() override;
    void onLauncherDestroy() override {}
};
