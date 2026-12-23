#pragma once

#include "ll/api/mod/NativeMod.h"

namespace bedieditor {

class BediEditor {
public:
    static BediEditor& getInstance();

    BediEditor() : mSelf(*ll::mod::NativeMod::current()) {}

    [[nodiscard]] ll::mod::NativeMod& getSelf() const { return mSelf; }

    bool load();
    bool enable();
    bool disable();

private:
    ll::mod::NativeMod& mSelf;
};

} // namespace bedieditor
