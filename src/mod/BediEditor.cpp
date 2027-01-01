#include "mod/BediEditor.h"

#include "diag/Log.h"
#include "helper/HookRegistry.h"
#include "helper/InputHandler.h"
#include "ui/GameAssets.h"
#include "ui/UiTheme.h"

#include <ll/api/mod/RegisterHelper.h>

namespace bedieditor {

BediEditor& BediEditor::getInstance() {
    static BediEditor instance;
    return instance;
}

bool BediEditor::load() {
    diag::init((getSelf().getModDir() / "logs" / "bedieditor.log").string());
    diag::log("=== BediEditor load() ===");
    diag::log("modDir: %s", getSelf().getModDir().string().c_str());
    assets::setModDir(getSelf().getModDir());
    getSelf().getLogger().info("BediEditor load(), modDir={}", getSelf().getModDir().string());
    // 界面设置（字号/主题/动画/不透明度）：在 ImGui 创建前载入，字号用于初始化字体图集
    UiTheme::getInstance().load();
    registerAllHooks();
    diag::log("load() done");
    return true;
}

bool BediEditor::enable() {
    diag::log("=== BediEditor enable() ===");
    getSelf().getLogger().info("BediEditor enable()");
    InputHandler::registerListeners();
    diag::log("enable() done");
    return true;
}

bool BediEditor::disable() {
    diag::log("=== BediEditor disable() ===");
    getSelf().getLogger().info("BediEditor disable()");
    InputHandler::unregisterListeners();
    // 先摘 hook（渲染线程不再进本模组代码），DX11Hook::shutdown 内部等 in-flight 帧退出
    unregisterAllHooks();
    UiTheme::getInstance().flush();
    diag::log("disable() done");
    return true;
}

} // namespace bedieditor

LL_REGISTER_MOD(bedieditor::BediEditor, bedieditor::BediEditor::getInstance());
