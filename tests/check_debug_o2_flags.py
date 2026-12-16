#!/usr/bin/env python3
"""Verify CMakeLists.txt per-file Debug -O2 and Release/MinSizeRel flag behavior."""
import json
import os
import shlex
import subprocess
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

REQUIRED_SOURCES = [
    "resolver/resolver.c",
    "src/allocator.c",
    "src/apply.c",
    "src/block.cpp",
    "src/data.c",
    "src/data.m",
    "src/event/event.c",
    "src/init.c",
    "src/mach.c",
    "src/object.c",
    "src/object.m",
    "src/once.c",
    "src/queue.c",
    "src/semaphore.c",
    "src/shims/lock.c",
    "src/source.c",
    "src/swift_concurrency.c",
    "src/voucher.c",
    "src/workgroup.c",
    "gen/src/protocolServer.c",
    "gen/src/protocolUser.c",
]

HARNESS_CMAKE = """
cmake_minimum_required(VERSION 3.13)
set(CMAKE_C_COMPILER_WORKS 1)
set(CMAKE_CXX_COMPILER_WORKS 1)
set(CMAKE_C_COMPILER "/usr/bin/cc")
set(CMAKE_CXX_COMPILER "/usr/bin/c++")
project(libdispatch_flag_test C CXX)
list(APPEND CMAKE_C_SOURCE_FILE_EXTENSIONS m)
set(CMAKE_C_FLAGS_RELEASE "-O3 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_RELWITHDEBINFO "-O2 -g -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_MINSIZEREL "-Os -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_C_FLAGS_DEBUG "-O0 -ggdb" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_RELWITHDEBINFO "-O2 -g -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_MINSIZEREL "-Os -DNDEBUG" CACHE STRING "" FORCE)
set(CMAKE_CXX_FLAGS_DEBUG "-O0 -ggdb" CACHE STRING "" FORCE)
set(ENABLE_TESTS FALSE)
function(mig defs)
    get_filename_component(stem "${defs}" NAME_WE)
    get_filename_component(rel_dir "${defs}" DIRECTORY)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${rel_dir}")
    foreach(sfx Server.c User.c .h Server.h)
        file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/${rel_dir}/${stem}${sfx}" "/* generated stub */\\n")
    endforeach()
endfunction()
function(add_circular name)
    cmake_parse_arguments(ARG "" "" "FAT;SOURCES;SIBLINGS;UPWARD;LINK_FLAGS" ${ARGN})
    set(srcs "")
    foreach(s IN LISTS ARG_SOURCES)
        if(s MATCHES "\\\\.m$")
            set_source_files_properties("${s}" PROPERTIES LANGUAGE C)
        endif()
        if(NOT s MATCHES "\\\\.S$")
            list(APPEND srcs "${s}")
        endif()
    endforeach()
    add_library(${name}_obj OBJECT ${srcs})
    add_library(${name} SHARED $<TARGET_OBJECTS:${name}_obj>)
endfunction()
function(add_darling_static_library name)
endfunction()
function(install)
endfunction()
macro(include_directories)
endmacro()
add_subdirectory("${DISPATCH_DIR}" dispatch_sub)
"""


class LibdispatchDebugO2FlagTest(unittest.TestCase):
    def configure_commands(self, build_type, root_dir=ROOT):
        with tempfile.TemporaryDirectory() as tmp:
            src_dir = os.path.join(tmp, "src")
            bld_dir = os.path.join(tmp, "bld")
            os.makedirs(src_dir)
            with open(os.path.join(src_dir, "CMakeLists.txt"), "w") as fh:
                fh.write(f'set(DISPATCH_DIR "{root_dir}")\n' + HARNESS_CMAKE)
            try:
                subprocess.run(
                    [
                        "cmake",
                        "-G", "Unix Makefiles",
                        "-S", src_dir,
                        "-B", bld_dir,
                        f"-DCMAKE_BUILD_TYPE={build_type}",
                        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON",
                    ],
                    check=True,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
            except subprocess.CalledProcessError as exc:
                self.fail(f"cmake failed ({build_type}):\n{exc.stderr}")
            with open(os.path.join(bld_dir, "compile_commands.json")) as fh:
                entries = json.load(fh)

        sub_bld = os.path.join(bld_dir, "dispatch_sub")
        by_target = {}
        for e in entries:
            f = e["file"]
            if os.path.commonpath([f, root_dir]) == root_dir:
                rel = os.path.relpath(f, root_dir)
            elif os.path.commonpath([f, sub_bld]) == sub_bld:
                rel = "gen/" + os.path.relpath(f, sub_bld)
            else:
                rel = f
            tokens = shlex.split(e["command"])
            dir_segs = [seg[:-4] for tok in tokens if ".dir/" in tok for seg in tok.split("/") if seg.endswith(".dir")]
            self.assertTrue(dir_segs, f"missing .dir/ target segment in {tokens}")
            by_target.setdefault(dir_segs[0], {})[rel] = tokens
        return by_target

    def test_empty_and_debug_configs(self):
        for cfg in ("", "Debug"):
            cmds = self.configure_commands(cfg)
            disp = cmds["libdispatch_shared_obj"]
            self.assertEqual(len(disp), 33, f"expected 33 dispatch sources, got {len(disp)}")
            for rel, toks in disp.items():
                self.assertIn("-O2", toks, (cfg, rel))
                self.assertIn("-fno-strict-aliasing", toks, (cfg, rel))
                self.assertNotIn("-O0", toks[toks.index("-O2"):], (cfg, rel))
                if cfg == "Debug":
                    self.assertIn("-ggdb", toks, (cfg, rel))
            for rel in REQUIRED_SOURCES:
                self.assertIn(rel, disp, (cfg, rel))
            self.assertIn("-Wno-return-type", disp["src/object.m"], cfg)

    def test_release_relwithdebinfo_and_minsizerel_preserve_optimization(self):
        expected_opt = {"Release": "-O3", "RelWithDebInfo": "-O2", "MinSizeRel": "-Os"}
        opt_tokens = ("-O0", "-O1", "-O2", "-O3", "-Os")
        for cfg, exp in expected_opt.items():
            cmds = self.configure_commands(cfg)
            disp = cmds["libdispatch_shared_obj"]
            self.assertEqual(len(disp), 33)
            for rel, toks in disp.items():
                self.assertNotIn("-fno-strict-aliasing", toks, (cfg, rel))
                self.assertEqual([t for t in toks if t in opt_tokens], [exp], (cfg, rel))
            self.assertIn("-Wno-return-type", disp["src/object.m"], cfg)


if __name__ == "__main__":
    unittest.main(verbosity=2)
