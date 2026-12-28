"""Compile the lwIP stack bundled with framework-stm32cubef4 (no-OS mode)."""
from pathlib import Path

Import("env")  # Provided by PlatformIO/SCons.

src = (Path(env.PioPlatform().get_package_dir("framework-stm32cubef4"))
       / "Middlewares" / "Third_Party" / "LwIP" / "src")
if not (src / "core" / "init.c").is_file():
    raise RuntimeError("lwIP source not found in " + str(src))

env.AppendUnique(CPPPATH=[str(src / "include"),
                          str(Path(env.subst("$PROJECT_DIR")) / "include")])
env.BuildSources(
    "$BUILD_DIR/lwip",
    str(src),
    src_filter=["-<*>", "+<core/*.c>", "+<core/ipv4/*.c>", "+<netif/ethernet.c>"],
)
