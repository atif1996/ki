#!/usr/bin/env python3
"""Phase 0 repository checks for ki.

Subcommands:
    policy     T0.13: no ``throw``, ``substr`` or loop conditions GCC miscompiles in the library sources.
    versions   T0.9: CMakeLists.txt, vcpkg.json and the Conan recipe agree on the version.
    deps       T0.12: the Conan graph and vcpkg manifest contain no forbidden dependencies.
    consumers  T0.5, T0.7, T0.8a, T0.12: install ki with plain CMake, then build and run a
               find_package consumer and an add_subdirectory consumer against it.
    fuzz       T6.8: build the fuzzers with the Clang in CXX and run each for a time.
    results    run the built test programs and keep their results as Catch2 XML, with the commit tested.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FORBIDDEN_DEPENDENCIES = re.compile(r"civetweb|prometheus-cpp::pull|libpq|postgresql", re.IGNORECASE)


def run(cmd, **kwargs):
    """Run a command, echoing it, and return its completed process; raise on failure."""
    print("+", " ".join(str(c) for c in cmd), flush=True)
    return subprocess.run(cmd, check=True, **kwargs)


def strip_comments_and_strings(source):
    """Remove C++ comments and string/character literals so keyword searches see only code."""
    pattern = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', re.DOTALL)
    return pattern.sub(lambda m: "\n" * m.group(0).count("\n"), source)


FUZZERS = ("http1_parser", "file_headers")

POLICY_RULES = {
    "throw": re.compile(r"\bthrow\b"),
    # substr throws std::out_of_range; ki::detail::sub clamps instead.
    "substr": re.compile(r"\.substr\("),
}


def loop_conditions(code):
    """Yield the offset and text of each while and for loop's parentheses, however many lines they span."""
    for loop in re.finditer(r"\b(?:while|for)\s*\(", code):
        depth = 0
        for end in range(loop.end() - 1, len(code)):
            depth += {"(": 1, ")": -1}.get(code[end], 0)
            if depth == 0:
                yield loop.start(), code[loop.end():end]
                break


def check_policy(_args):
    """Fail if library headers or sources break a policy rule."""
    offenders = []
    for directory in ("ki",):
        for path in sorted((ROOT / directory).rglob("*")):
            # Tests sit next to the code; the rules are for the library, not for its tests.
            if path.suffix not in {".hpp", ".cpp", ".ixx", ".cppm", ".h", ".ipp"} or path.name.endswith(".test.cpp"):
                continue
            code = strip_comments_and_strings(path.read_text(encoding="utf-8"))
            for lineno, line in enumerate(code.splitlines(), start=1):
                for rule, pattern in POLICY_RULES.items():
                    if pattern.search(line):
                        offenders.append(f"{path.relative_to(ROOT)}:{lineno} ({rule})")
            for start, condition in loop_conditions(code):
                # GCC 15 evaluates the co_await whatever the other operand is, in a loop's condition only.
                if re.search(r"\bco_await\b", condition) and re.search(r"&&|\|\|", condition):
                    offenders.append(f"{path.relative_to(ROOT)}:{code.count(chr(10), 0, start) + 1} "
                                     "(co_await with && or || in a loop condition)")
    if offenders:
        print("not allowed in ki's library code:", *offenders, sep="\n  ")
        return 1
    print("policy: the library code under ki/ follows every rule")
    return 0


def check_versions(_args):
    """Fail if the version in CMakeLists.txt, vcpkg.json and the Conan recipe differ."""
    cmake = re.search(r"project\(ki\s+VERSION\s+(\S+)", (ROOT / "CMakeLists.txt").read_text()).group(1)
    vcpkg = json.loads((ROOT / "vcpkg.json").read_text())["version-semver"]
    inspect = run(["conan", "inspect", str(ROOT), "--format=json"], capture_output=True, text=True)
    conan = json.loads(inspect.stdout)["version"]
    versions = {"CMakeLists.txt": cmake, "vcpkg.json": vcpkg, "conanfile.py": conan}
    print("versions:", versions)
    return 0 if len(set(versions.values())) == 1 else 1


def check_deps(args):
    """Fail if the Conan graph or the vcpkg manifest pulls in a forbidden dependency."""
    cmd = ["conan", "graph", "info", str(ROOT), "--format=json", "-s", f"compiler.cppstd={args.cppstd}"]
    graph = json.loads(run(cmd, capture_output=True, text=True).stdout)
    refs = sorted(node["ref"] for node in graph["graph"]["nodes"].values() if node.get("ref"))
    manifest = json.loads((ROOT / "vcpkg.json").read_text())
    vcpkg_deps = [d if isinstance(d, str) else d["name"] for d in manifest.get("dependencies", [])]
    for feature in manifest.get("features", {}).values():
        vcpkg_deps += [d if isinstance(d, str) else d["name"] for d in feature.get("dependencies", [])]
    print("conan graph:", refs)
    print("vcpkg dependencies:", vcpkg_deps)
    bad = [d for d in refs + vcpkg_deps if FORBIDDEN_DEPENDENCIES.search(d)]
    if bad:
        print("forbidden dependencies:", bad)
        return 1
    return 0


def find_executable(build_dir, name):
    """Return the path of an executable built under build_dir, for single- and multi-config generators."""
    suffix = ".exe" if os.name == "nt" else ""
    matches = [p for p in Path(build_dir).rglob(name + suffix) if p.is_file() and "CMakeFiles" not in p.parts]
    if not matches:
        raise FileNotFoundError(f"{name}{suffix} not found under {build_dir}")
    return matches[0]


def run_consumer(executable, expected_version, extra_path=None):
    """Run a consumer executable and check that it reports the expected version."""
    env = dict(os.environ)
    if extra_path:
        env["PATH"] = os.pathsep.join([str(extra_path), env.get("PATH", "")])
    output = run([str(executable)], capture_output=True, text=True, env=env).stdout.strip()
    print(output)
    if output != f"ki {expected_version}":
        raise RuntimeError(f"{executable} printed {output!r}, expected 'ki {expected_version}'")


def check_consumers(args):
    """Install ki with plain CMake and build find_package and add_subdirectory consumers against it."""
    work = Path(args.work_dir).resolve()
    shutil.rmtree(work, ignore_errors=True)
    deps = Path(args.deps).resolve()
    prefix = work / "prefix"
    version = re.search(r"project\(ki\s+VERSION\s+(\S+)", (ROOT / "CMakeLists.txt").read_text()).group(1)
    common = ["-G", "Ninja", f"-DCMAKE_BUILD_TYPE={args.config}", f"-DBUILD_SHARED_LIBS={'ON' if args.shared else 'OFF'}"]
    if std_modules := os.environ.get("KI_STD_MODULES"):
        common.append(f"-DCMAKE_CXX_STDLIB_MODULES_JSON={std_modules}")
    build = ["--config", args.config]

    # T0.5: plain CMake install, then a find_package consumer with only CMAKE_PREFIX_PATH set.
    run(["cmake", "-S", ROOT, "-B", work / "ki", *common, "-DKI_BUILD_TESTS=OFF",
         f"-DCMAKE_PREFIX_PATH={deps}", f"-DCMAKE_INSTALL_PREFIX={prefix}"])
    run(["cmake", "--build", work / "ki", *build])
    run(["cmake", "--install", work / "ki", *build])
    run(["cmake", "-S", ROOT / "tests" / "consumer", "-B", work / "consumer", *common,
         f"-DCMAKE_PREFIX_PATH={prefix};{deps}"])
    run(["cmake", "--build", work / "consumer", *build])
    run_consumer(find_executable(work / "consumer", "consumer"), version, extra_path=prefix / "bin")

    # T0.12: the installed package configuration references no forbidden dependency.
    config_dir = next(prefix.rglob("ki-config.cmake")).parent
    for config in config_dir.glob("*.cmake"):
        if FORBIDDEN_DEPENDENCIES.search(config.read_text()):
            raise RuntimeError(f"{config} references a forbidden dependency")

    # T0.7: add_subdirectory consumer; ki must not build its tests there.
    run(["cmake", "-S", ROOT / "tests" / "consumer" / "subproject", "-B", work / "subproject", *common,
         f"-DKI_SOURCE_DIR={ROOT}", f"-DCMAKE_PREFIX_PATH={deps}"])
    run(["cmake", "--build", work / "subproject", *build])
    run_consumer(find_executable(work / "subproject", "subproject_check"), version)
    print("consumers: find_package and add_subdirectory consumers built and ran")
    return 0


def check_fuzz(args):
    """Build the fuzzers and run each; a finding is written to the work directory and fails the check."""
    work = Path(args.work_dir).resolve()
    run(["cmake", "-S", ROOT, "-B", work, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", "-DKI_BUILD_TESTS=OFF", "-DKI_BUILD_FUZZERS=ON",
         f"-DCMAKE_PREFIX_PATH={Path(args.deps).resolve()}"])
    for name in FUZZERS:
        corpus = work / "corpus" / name
        corpus.mkdir(parents=True, exist_ok=True)
        run(["cmake", "--build", work, "--target", f"ki_fuzz_{name}", "--parallel"])
        run([find_executable(work, f"ki_fuzz_{name}"), corpus, f"-dict={ROOT / 'tests' / 'fuzz' / 'http.dict'}",
             f"-max_total_time={args.seconds}", "-max_len=4096", "-print_final_stats=1",
             f"-artifact_prefix={work}/{name}-"])
    return 0


def save_results(args):
    """Run every test program and write one XML file for the platform, and a file naming the commit and compiler."""
    build, output = Path(args.build).resolve(), Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    compilers = {" ".join(re.findall(r'set\(CMAKE_CXX_COMPILER_(?:ID|VERSION) "([^"]+)"\)', path.read_text()))
                 for path in build.rglob("CMakeCXXCompiler.cmake")}
    (output / f"build-environment-{args.platform}.txt").write_text(
        f"platform: {args.platform}\ncommit: {args.commit}\ncompiler: {', '.join(sorted(compilers))}\n")

    programs = sorted(path for path in build.rglob("*_tests*")
                      if path.is_file() and path.suffix in {"", ".exe"} and "CMakeFiles" not in path.parts)
    if not programs:
        raise SystemExit(f"results: no test programs under {build}")
    platform = ET.Element("Platform", name=args.platform)
    failed = []
    for program in programs:
        part = output / f"{program.stem}.xml"
        command = [program, "--reporter", "console", "--reporter", f"xml::out={part}"]
        if subprocess.run(command, check=False).returncode != 0:
            failed.append(program.stem)
        # A program that crashed leaves a file that does not parse. It stays, and no platform file claims the rest.
        platform.append(ET.parse(part).getroot())
    ET.ElementTree(platform).write(output / f"platform-{args.platform}.xml", encoding="utf-8", xml_declaration=True)
    for program in programs:
        (output / f"{program.stem}.xml").unlink()
    count = len(list(platform.iter("TestCase")))
    print(f"results: {count} test cases of {len(programs)} programs; failed: {failed or 'none'}")
    return 1 if failed else 0


def main():
    """Parse arguments and dispatch to the selected check."""
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("policy").set_defaults(func=check_policy)
    sub.add_parser("versions").set_defaults(func=check_versions)
    deps = sub.add_parser("deps")
    deps.add_argument("--cppstd", default="23")
    deps.set_defaults(func=check_deps)
    consumers = sub.add_parser("consumers")
    consumers.add_argument("--deps", required=True, help="directory holding the dependencies' CMake config files")
    consumers.add_argument("--config", default="Release")
    consumers.add_argument("--shared", action="store_true")
    consumers.add_argument("--work-dir", default=str(ROOT / "build" / "consumer-check"))
    consumers.set_defaults(func=check_consumers)
    fuzz = sub.add_parser("fuzz")
    fuzz.add_argument("--deps", required=True, help="directory holding the dependencies' CMake config files")
    fuzz.add_argument("--seconds", type=int, default=60)
    fuzz.add_argument("--work-dir", default=str(ROOT / "build" / "fuzz"))
    fuzz.set_defaults(func=check_fuzz)
    results = sub.add_parser("results")
    results.add_argument("--build", required=True, help="directory holding the built test programs")
    results.add_argument("--platform", required=True)
    results.add_argument("--commit", required=True)
    results.add_argument("--output", default=str(ROOT / "results"))
    results.set_defaults(func=save_results)
    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
