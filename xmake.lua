-- BediEditor（1.26.51 兼容分支）：游戏内世界编辑器（LeviLamina Client 原生模组）
-- 版本基线：Minecraft Bedrock 1.26.51.x / LeviLamina Client 26.51.9 / Windows x64 / clang-cl
-- 26.60 主线见 ../BediEditor；本目录只面向 1.26.51，源码与主线保持一致，差异集中在依赖版本与版本相关 API。
add_rules("mode.debug", "mode.release")
set_license("MIT")
set_policy("package.requires_lock", true)

-- LeviBuildScript 的 linkrule/modpacker 读取此选项；本模组仅支持客户端
option("target_type")
    set_default("client")
    set_showmenu(true)
    set_values("client")
option_end()

-- 本地 xmake-repo（已对包下载 URL 做 gh-proxy 镜像处理，含自写 client-sdk 配方）
add_repositories("levimc-repo xmake-repo")

-- LeviLamina 客户端 SDK（预编译运行时 + 头文件 + 导入库）；26.51 分支用 26.51.9
add_requires("levilamina-client-sdk 26.51.9", {configs = {shared = true}})
add_requires("levibuildscript")
add_requires("imgui v1.91.9", {configs = {shared = false, win32 = true, dx11 = true}})
add_requires("nlohmann_json v3.12.0")
add_requires("stb 2025.03.14")

if not has_config("vs_runtime") then
    set_runtimes("MD")
end

target("BediEditor")
    add_rules("@levibuildscript/linkrule")
    add_rules("@levibuildscript/modpacker", {modVersion = "1.9.0"})

    add_packages("levilamina-client-sdk", "imgui", "nlohmann_json", "stb")

    set_kind("shared")
    set_languages("c++20")
    set_symbols("debug")

    if is_plat("windows") then
        add_syslinks("d3d11", "d3d12", "dxgi", "user32", "dwmapi", "imm32")
        add_defines("NOMINMAX", "UNICODE", "_AMD64_")
        -- LeviLamina 要求 /EHa；xmake 默认关异常，这里显式对齐
        set_exceptions("none")
        add_cxflags("/EHa", "/utf-8")
        add_cxflags(
            "-Wno-microsoft-cast",
            "-Wno-invalid-offsetof",
            "-Wno-c++2b-extensions",
            "-Wno-microsoft-include",
            "-Wno-overloaded-virtual",
            "-Wno-ignored-qualifiers",
            "-Wno-missing-field-initializers",
            "-Wno-potentially-evaluated-expression",
            "-Wno-pragma-system-header-outside-header",
            {tools = {"clang_cl"}}
        )
        set_toolchains("clang-cl")
    end

    add_headerfiles("src/**.h")
    add_files("src/**.cpp")
    add_includedirs("src")

    after_build(function(target)
        -- 输出到 dist/mods/BediEditor/，可直接拷进 <instance>/mods/
        local outdir = path.join(os.projectdir(), "dist", "mods", "BediEditor")
        os.mkdir(outdir)
        os.cp(target:targetfile(), path.join(outdir, "BediEditor.dll"))
        -- modpacker 规则同时生成 bin/BediEditor/（含填好占位符的 manifest.json），
        -- 这里同步一份到 dist
        local packedManifest = path.join(os.projectdir(), "bin", "BediEditor", "manifest.json")
        if os.isfile(packedManifest) then
            os.cp(packedManifest, path.join(outdir, "manifest.json"))
        else
            -- 兜底：自己填占位符
            local manifest = io.readfile(path.join(os.projectdir(), "manifest.json"))
            manifest = manifest:gsub("%${modName}", "BediEditor")
                               :gsub("%${modFile}", "BediEditor.dll")
                               :gsub("%${modVersion}", "1.9.0")
            io.writefile(path.join(outdir, "manifest.json"), manifest)
        end
        -- 实体外观图等资源（mods/BediEditor/assets/entities/*.png）
        local assets = path.join(os.projectdir(), "assets")
        if os.isdir(assets) then
            local dst = path.join(outdir, "assets")
            os.tryrm(dst)
            os.cp(assets, dst)
        end
        print("packaged -> " .. outdir)
    end)
