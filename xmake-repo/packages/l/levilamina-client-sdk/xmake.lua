-- LeviLamina Client SDK 本地配方（BediEditor 自写）。
-- 思路：不编译 LeviLamina 本体，直接消费官方发布的客户端运行时（LeviLamina.dll）
-- 与同 tag 的源码头文件；用 VS 的 dumpbin/lib 生成导入库；完整的 mc/ 游戏头文件
-- 由 bedrockdata 包提供。资产 URL 已走 gh-proxy 镜像（本机直连 GitHub CDN 不稳定）。
-- 参考实现：amatouhake/Lamium 的 packages/levilamina-client-sdk.lua（LGPL-3.0，见 docs/PROVENANCE.md）。
package("levilamina-client-sdk")
    set_homepage("https://github.com/LiteLDev/LeviLamina")
    set_description("LeviLamina client headers and release import library")
    set_license("LGPL-3.0")

    -- 头文件来源：同 tag 的源码 zip
    add_urls("https://gh-proxy.com/https://github.com/LiteLDev/LeviLamina/archive/refs/tags/v$(version).zip")
    add_versions("26.60.4", "c2e1207b604b9a38edcbf72d52be75601e450dc34950c0863c7171a63594cad9")
    -- 1.26.51 / LeviLamina 26.51.9（BediEditor 26.51 分支）
    add_versions("26.51.9", "fc1b9a30af88ac4e64ed4b04384fb1f2fd4969930bbc148cfa90fcb064bf25b1")

    -- 运行时来源：官方 client release zip（含 LeviLamina.dll）
    add_resources("26.60.4", "runtime",
        "https://gh-proxy.com/https://github.com/LiteLDev/LeviLamina/releases/download/v26.60.4/levilamina-v26.60.4-client-release-windows-x64.zip",
        "271594031c223d2de8f8f2137ba01320bafa6ba04128f0b9f4af0fb3763b4596")
    add_resources("26.51.9", "runtime",
        "https://gh-proxy.com/https://github.com/LiteLDev/LeviLamina/releases/download/v26.51.9/levilamina-v26.51.9-client-release-windows-x64.zip",
        "0239fcc46becc26e9170c8a88b080d44c50018b0f52f24140355f61d1349ca26")

    add_defines("LL_PLAT_C", "ENTT_PACKED_PAGE=128", "ENTT_SPARSE_PAGE=4096", "ENTT_NO_MIXIN")
    add_links("LeviLamina")
    add_deps("entt v4.0.0", "expected-lite v0.8.0", "fmt 11.2.0", "gsl v4.2.0",
        "glm 1.0.1", "leveldb 1.23", "magic_enum v0.9.7", "nlohmann_json v3.12.0",
        "rapidjson 2025.02.05", "type_safe v0.2.4", "pcg_cpp v1.0.0", "pfr 2.1.1",
        "symbolprovider v1.3.0", "parallel-hashmap v2.0.0", "concurrentqueue v1.0.4",
        "stb 2025.03.14", "bedrockdata v26.60.5-client.11")

    on_load(function(package)
        -- 依赖随版本变化：26.51.9 用 bedrockdata v26.51.1-client.12（客户端 1.26.51）
        if package:version_str() == "26.51.9" then
            package:add("deps", "bedrockdata v26.51.1-client.12")
            package:add("defines", "BEDI_VERSION_26_51")
        end
    end)

    on_fetch(function(package, opt)
        if opt.system then
            return false
        end
        local result = package:find_package("xmake::" .. package:name(), {
            require_version = package:version_str(),
            external        = opt.external,
            force           = opt.force
        })
        if result then
            -- 该 .lib 只是 DLL 导入记录；把包标记为共享链接，运行时 DLL 不随包分发
            result.shared = true
            result.static = nil
        end
        return result
    end)

    on_install("windows|x64", function(package)
        import("core.tool.toolchain")
        import("lib.detect.find_tool")

        local msvc = toolchain.load("msvc", {plat = package:plat(), arch = package:arch()})
        assert(msvc:check(), "Visual Studio C++ tools are required")
        local envs      = msvc:runenvs()
        local dumpbin   = assert(find_tool("dumpbin", {envs = envs}), "dumpbin not found")
        local librarian = assert(find_tool("lib", {envs = envs}), "MSVC lib not found")

        -- 1) 生成 LeviLamina 导入库
        local dll         = path.join(package:resourcedir("runtime"), "LeviLamina", "LeviLamina.dll")
        local exports     = os.iorunv(dumpbin.program, {"/nologo", "/exports", dll}, {envs = envs})
        local definitions = {"LIBRARY LeviLamina.dll", "EXPORTS"}
        for line in exports:gmatch("[^\r\n]+") do
            local symbol = line:match("^%s*%d+%s+%x+%s+%x+%s+(%S+)")
            if symbol then
                table.insert(definitions, "    " .. symbol)
            end
        end
        assert(#definitions > 2, "No exports found in the LeviLamina client runtime")
        io.writefile("LeviLamina.def", table.concat(definitions, "\n") .. "\n")
        os.vrunv(
            librarian.program,
            {"/nologo", "/machine:x64", "/def:LeviLamina.def", "/out:LeviLamina.lib"},
            {envs = envs}
        )
        os.cp("LeviLamina.lib", package:installdir("lib"))

        -- 2) 拷贝 ll/api 与 mc 头文件（源码树的 src 与 src-client 都是 include root）
        for _, root in ipairs({"src", "src-client"}) do
            for _, pattern in ipairs({"ll/api/**.h", "mc/**.h"}) do
                for _, header in ipairs(os.files(path.join(root, pattern))) do
                    local destination = path.join(package:installdir("include"), path.relative(header, root))
                    os.mkdir(path.directory(destination))
                    os.cp(header, destination)
                end
            end
        end
        assert(
            os.isfile(path.join(package:installdir("include"), "ll/api/memory/MemoryOperators.h")),
            "SDK API headers were not installed"
        )

        os.cp("COPYING", package:installdir("share", "licenses"))
        os.cp("COPYING.LESSER", package:installdir("share", "licenses"))
    end)
package_end()
