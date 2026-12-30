# PS3: every library below is either impossible or untried on the Cell PPU
# (LuaJIT has no PPC64 support at all - it aborts configure with
# 'lj_arch.h:320: #error "No support for PPC64"'), and xrCore needs none of
# them. They are skipped so configure stays quiet and the core milestone can be
# built; re-enable them one at a time together with the target that consumes
# them (xrCDB -> OPCODE, xrEngine -> imgui, xrGame -> luabind/LuaJIT/ODE/GameSpy).
if (XRAY_PS3)
    message(STATUS "Externals: PS3 build enables OPCODE, luabind, xrLuaFix, "
                   "imgui and a PS3-STUB Lua C API; skips (LuaJIT JIT engine, ode, GameSpy)")
    add_subdirectory(OPCODE)

    # PS3-STUB: LuaJIT has no PPC64 backend, so xrLuaFix/luabind link against a
    # no-op Lua C API stub instead. Scripts do not run yet; this only satisfies
    # the engine's script symbols and keeps the API surface buildable.
    add_library(xrLuaJIT STATIC
        "${PS3_PLATFORM_DIR}/lua/lua_ps3_stub.c"
    )
    target_include_directories(xrLuaJIT PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/LuaJIT/src"
    )
    target_compile_options(xrLuaJIT PRIVATE -Wall)

    add_subdirectory(luabind)
    add_subdirectory(xrLuaFix)
    add_subdirectory(imgui-proj)
    return()
endif()

if (XRAY_USE_LUAJIT)
    add_subdirectory(LuaJIT-proj)
else()
    find_package(Lua51 REQUIRED)
endif()

add_subdirectory(luabind)
add_subdirectory(xrLuaFix)
add_subdirectory(OPCODE)
add_subdirectory(ode)

# Silence all warnings for external libraries
add_compile_options(${XRAY_DISABLE_WARNINGS})

add_subdirectory(GameSpy)
add_subdirectory(imgui-proj)

if (NOT TARGET xrLuabind)
    message(FATAL_ERROR
        "You probably have downloaded OpenXRay sources as ZIP archive, you can't do that. Use git to clone the repository.\n"
        "Read the build instructions: https://github.com/OpenXRay/xray-16/wiki"
    )
endif()
