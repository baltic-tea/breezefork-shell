set_project("shell")
local version = "0.2.0"

option("asan")
    set_default(false)
    set_showmenu(true)
    set_description("Enable AddressSanitizer (ASan) support")
option_end()


set_exceptions("cxx")
set_languages("c++2b", "c11")
set_warnings("all") 
add_rules("plugin.compile_commands.autoupdate", {outputdir = "build"})
add_rules("mode.releasedbg")

-- Cap default parallel compile jobs on memory-constrained hosts when -j is omitted;
-- heavy C++23 TUs (reflect-cpp, yalantinglibs) peak >1.1 GiB per clang-cl process.
rule("cap_jobs_by_ram")
    set_kind("project")
    before_build(function ()
        import("core.base.option")
        if option.options().jobs ~= nil then
            return
        end
        local mem = os.meminfo()
        local avail = mem and mem.availsize or 0
        local total = mem and mem.totalsize or 0
        local cap = math.max(1, math.floor(math.max(avail - 1024, 0) / 1536))
        if total > 0 then
            cap = math.min(cap, math.max(1, math.floor(total / 2048)))
        end
        local current = tonumber(option.get("jobs")) or 1
        if cap < current then
            option.defaults().jobs = tostring(cap)
            print(string.format("cap_jobs_by_ram: capping build jobs %d -> %d (avail=%d MiB, total=%d MiB)", current, cap, avail, total))
        end
    end)
rule_end()
add_rules("cap_jobs_by_ram")

includes("deps/blook.lua")
includes("deps/breeze-ui.lua")
includes("deps/yalantinglibs.lua")
includes("deps/breeze-js.lua")

add_requires("breeze-glfw", {alias = "glfw"})
add_requires("blook 9c24a0b6e7c7055adcd8f440a558f84f831e4f0f", "glad 0.1.36",
    "reflect-cpp v0.22.0", "wintoast v1.3.1", "breeze-ui", "watcher", "breeze-js-runtime")
add_requires("fmt", {configs = {header_only = true}})
add_requires("spdlog", {configs = {fmt_external = true}})

if has_config("asan") then
    add_defines("_DISABLE_VECTOR_ANNOTATION", "_DISABLE_STRING_ANNOTATION", "_DISABLE_OPTIONAL_ANNOTATION", "_ASAN_")
end

rule("msvc_clang_asan")
    on_config(function (target)
        if not has_config("asan") then
            return
        end
        target:add("cxflags", "-fsanitize=address")
        local compiler = target:tool("cxx")
        local runtime = "clang_rt.asan_dynamic-x86_64"
        local asan_lib = os.iorunv(compiler, {"--print-file-name=" .. runtime .. ".lib"}):trim()
        assert(os.isfile(asan_lib), "Clang ASan library not found: " .. asan_lib)
        local asan_dir = path.directory(asan_lib)
        assert(os.isfile(path.join(asan_dir, runtime .. ".dll")), "Clang ASan runtime DLL not found")
        local thunk_name = (target:kind() == "shared")
            and "clang_rt.asan_dll_thunk-x86_64.lib"
            or "clang_rt.asan_dynamic_runtime_thunk-x86_64.lib"
        target:add("linkdirs", asan_dir)
        target:add("links", runtime)
        target:add("ldflags", "/WHOLEARCHIVE:" .. thunk_name, "/INFERASANLIBS:NO", {force = true})
        target:add("shflags", "/WHOLEARCHIVE:" .. thunk_name, "/INFERASANLIBS:NO", {force = true})
        target:add("runenvs", "PATH", asan_dir)
    end)
rule_end()

add_requires("yalantinglibs", {
    configs = {
        ssl = true
    }
})

target("ui_test")
    set_default(false)
    set_kind("binary")
    add_packages("breeze-ui", "spdlog", "fmt")
    add_files("src/ui_test/*.cc")
    set_encodings("utf-8")
    add_tests("defualt")

target("shell")
    set_kind("shared")
    add_headerfiles("src/shell/**.h")
    add_includedirs("src/", {
        public = true
    })

    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_packages("blook", "reflect-cpp", "wintoast", "yalantinglibs", "breeze-ui", "watcher", "spdlog", "fmt", "breeze-js-runtime")
    add_syslinks("oleacc", "ole32", "oleaut32", "uuid", "comctl32", "comdlg32", "gdi32", "user32", "shell32", "kernel32", "advapi32", "psapi", "dbghelp", "version", "bcrypt")
    add_rules("utils.bin2obj", {
        extensions = {".js"}
    })
    set_version(version)
    set_configdir("src/shell")
    add_configfiles("src/shell/build_info.h.in")
    add_configfiles("src/shell/version.rc.in", {filename_only = true})
    on_config(function (package)
        local git_commit_hash = os.iorun("git rev-parse --short HEAD"):trim()
        local git_branch_name = os.iorun("git describe --all"):trim()
        local build_date_time = os.date("%Y-%m-%d %H:%M:%S")
        package:set("configvar", "GIT_COMMIT_HASH", git_commit_hash or "null")
        package:set("configvar", "GIT_BRANCH_NAME", git_branch_name or "null")
        package:set("configvar", "BUILD_DATE_TIME", build_date_time)
    end)
    on_run(function (target)
        if is_host("windows") then
            local cmd = "rundll32.exe " .. target:targetfile() .. ",func"
            os.exec(cmd)
        end
    end)
    add_files("src/shell/script/script.js")
    add_files("src/shell/**.cc", "src/shell/*.rc")
    add_syslinks("Winhttp", "rstrtmgr")
    set_encodings("utf-8")
    add_rules("msvc_clang_asan")

target("asan_test")
    set_kind("binary")
    add_deps("shell")
    add_files("src/asan/asan_main.cc")
    add_rules("msvc_clang_asan")

target("inject")
    set_kind("binary")
    set_version(version)
    add_syslinks("psapi", "user32", "shell32", "kernel32", "advapi32", "taskschd", "ole32", "oleaut32", "taskschd", "comsupp", "version")
    add_files("src/inject/*.cc", "src/inject/*.rc")
    add_packages("breeze-ui", "spdlog", "fmt")
    set_basename("breeze")
    set_encodings("utf-8")
    set_configdir("src/inject")
    add_configfiles("src/inject/version.rc.in", {filename_only = true})
    add_rules("utils.bin2c", {
        extensions = {".png"}
    })
    add_files("resources/icon-small.png")
    add_ldflags("/subsystem:windows")

target("shell_test_child")
    set_default(false)
    set_kind("binary")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN")
    add_files("tests/native/test_child.cc")
    set_encodings("utf-8")
    add_rules("msvc_clang_asan")

target("shell_tests")
    set_default(false)
    set_kind("binary")
    add_deps("shell_test_child")
    add_defines("NOMINMAX", "WIN32_LEAN_AND_MEAN", "BREEZE_SHELL_TESTS")
    add_includedirs("src/")
    add_packages("blook", "reflect-cpp", "wintoast", "yalantinglibs", "breeze-ui", "watcher", "spdlog", "fmt", "breeze-js-runtime")
    add_syslinks("oleacc", "ole32", "oleaut32", "uuid", "comctl32", "comdlg32", "gdi32", "user32", "shell32", "kernel32", "advapi32", "psapi", "dbghelp", "version", "bcrypt")
    add_rules("utils.bin2obj", {
        extensions = {".js"}
    })
    set_version(version)
    set_configdir("src/shell")
    add_configfiles("src/shell/build_info.h.in")
    add_files("src/shell/script/script.js")
    add_files("src/shell/**.cc", "tests/native/*.cc")
    add_syslinks("Winhttp", "rstrtmgr")
    remove_files("tests/native/test_child.cc")
    set_encodings("utf-8")
    add_rules("msvc_clang_asan")
