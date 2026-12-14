import require_python  # noqa: F401  (first: stops an old Python before anything else runs)

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / ".toolchain" / "llvm-mingw-linux" / "bin"
PROJECT_DIRS = ("GWToolboxdll", "plugins", "Core", "RestClient")
VENDORED = ("imgui_impl_", r"imconfig\.h", "ToolboxIni", "sha1")


def parse_arguments():
    parser = argparse.ArgumentParser(description="Run clang-tidy over the project's own sources. Vendored dependencies under build/ and Dependencies/ are skipped.")
    parser.add_argument("--build-dir", type=Path, default=Path("build/Linux/relwithdebinfo"), help="folder holding compile_commands.json")
    parser.add_argument("--jobs", type=int, help="parallel clang-tidy instances")
    parser.add_argument("--fix", action="store_true", help="apply the fixes clang-tidy suggests")
    parser.add_argument("--checks", help="comma-separated checks to run instead of the .clang-tidy list (use with --fix to limit what gets rewritten)")
    parser.add_argument("--apply-replacements", type=Path, help="clang-apply-replacements binary to use with --fix (default: the one on PATH)")
    parser.add_argument("paths", nargs="*", help="regex on the file path, relative to the repo; default: every project source")
    return parser.parse_args()


def file_filter(paths):
    project = "|".join(re.escape(directory) for directory in PROJECT_DIRS)
    vendored = "|".join(VENDORED)
    prefix = rf"^{re.escape(str(ROOT))}[\\/](?=(?:{project})[\\/])(?!.*(?:{vendored}))"
    if not paths:
        return [prefix]
    return [rf"{prefix}.*(?:{'|'.join(paths)})"]


def main():
    arguments = parse_arguments()
    build_dir = ROOT / arguments.build_dir
    if not (build_dir / "compile_commands.json").is_file():
        sys.exit(f"error: no compile_commands.json in {build_dir}; configure the build first (scripts/build.py)")
    command = [
        str(TOOLS / "run-clang-tidy"),
        "-clang-tidy-binary", str(TOOLS / "clang-tidy"),
        "-p", str(build_dir),
        "-quiet",
    ]
    if arguments.jobs:
        command += ["-j", str(arguments.jobs)]
    if arguments.checks:
        command.append(f"-checks=-*,{arguments.checks}")
    if arguments.fix:
        command.append("-fix")
        apply = arguments.apply_replacements or shutil.which("clang-apply-replacements")
        if not apply:
            sys.exit("error: clang-apply-replacements not found; pass --apply-replacements PATH")
        command += ["-clang-apply-replacements-binary", str(apply)]
    command += file_filter(arguments.paths)
    return subprocess.run(command, cwd=ROOT).returncode


if __name__ == "__main__":
    sys.exit(main())
