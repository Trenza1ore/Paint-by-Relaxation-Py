import os
import shutil
import sysconfig

from pybind11.setup_helpers import Pybind11Extension, build_ext
from setuptools import setup

# Some binary Python distributions record a compiler absent on the host.
# Keep explicit toolchain choices and the interpreter's original link flags.
if os.name == "posix":
    for key, fallback in (("CC", "cc"), ("CXX", "c++"), ("LDSHARED", "cc"), ("LDCXXSHARED", "c++")):
        command = sysconfig.get_config_var(key)
        if command and key not in os.environ:
            program, _, flags = command.partition(" ")
            if not shutil.which(program) and shutil.which(fallback):
                os.environ[key] = f"{fallback} {flags}".strip()

setup(
    packages=[],
    ext_modules=[
        Pybind11Extension(
            "paint_by_relaxation",
            [
                "python/bindings.cpp",
                "src/image.cpp",
                "src/geometry.cpp",
                "src/paint.cpp",
                "src/search.cpp",
                "src/render.cpp",
                "src/flow.cpp",
            ],
            include_dirs=["include"],
            cxx_std=17,
        )
    ],
    cmdclass={"build_ext": build_ext},
)
