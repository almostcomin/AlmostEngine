#!/usr/bin/env python3
"""
Common build utilities for 3rd-party projects.
Provides a generic function to build any CMake-based project.
"""

import os
import argparse
import shutil
import stat
from buildutils import run_cmake_build
from setupenv import add_target_argument
from thirdparties import REPO_ROOT, Get3rdPartyConf

# List of available configurations
VALID_CONFIGS = ["Debug", "Release", "RelWithDebInfo"]
ALL_CONFIGS = VALID_CONFIGS

def rmtree_force(path):
    """
    shutil.rmtree that survives read-only files on Windows.

    Git marks some files (e.g. .git pack files fetched by FetchContent)
    read-only, and Windows cannot unlink them without clearing the
    attribute first.
    """
    def _remove_readonly(func, path, _exc):
        os.chmod(path, stat.S_IWRITE)
        func(path)

    shutil.rmtree(path, onexc=_remove_readonly)

def BuildProject(name, default_args=None, extra_args_func=None, build_target=None, do_install=True, post_install_func=None):
    """
    Generic function to build a CMake-based 3rd-party project.

    Args:
        name: Registry key of the project in thirdparties.py ("SDL",
            "KTX-Software", ...). Source, build and install paths are
            resolved from the registry entry.
        default_args: List of default CMake arguments
        extra_args_func: Optional callable that takes (target, config) and returns additional args
        post_install_func: Optional callable invoked after each successful install.
            Signature: post_install_func(target, config, source_dir, install_dir, build_dir).
    """
    entry = Get3rdPartyConf(name)
    if entry.build_dir is None:
        raise ValueError(f"'{name}' is header-only (kind='{entry.kind}') and has no CMake build")

    parser = argparse.ArgumentParser(description=f"Build {name}")
    add_target_argument(parser)
    parser.add_argument("--config", choices=VALID_CONFIGS + ["All"], default="Release",
                        help="Build configuration (Debug, Release, RelWithDebInfo, or All)")
    args = parser.parse_args()

    source_dir = os.path.join(REPO_ROOT, entry.source_dir)
    build_base = os.path.join(REPO_ROOT, entry.build_dir)
    install_base = os.path.join(REPO_ROOT, entry.install_dir)

    # Determine which configs to build
    if args.config == "All":
        configs_to_build = ALL_CONFIGS
    else:
        configs_to_build = [args.config]

    for config_name in configs_to_build:
        print(f"\n{'='*60}")
        print(f"Building {name} for {args.target} ({config_name})")
        print(f"{'='*60}\n")

        build_dir = os.path.join(build_base, args.target, config_name)
        install_dir = os.path.join(install_base, args.target, config_name)

        extra_args = list(default_args) if default_args else []
        if extra_args_func:
            extra_args.extend(extra_args_func(args.target, config_name))

        run_cmake_build(
            source_dir=source_dir,
            build_dir=build_dir,
            install_dir=install_dir,
            config_name=config_name,
            target=args.target,
            extra_args=extra_args,
            do_build=True,
            do_install=do_install,
            build_target=build_target
        )

        if post_install_func is not None:
            post_install_func(args.target, config_name, source_dir, install_dir, build_dir)

        print(f"\n✅ {name} built for {args.target} ({config_name})")