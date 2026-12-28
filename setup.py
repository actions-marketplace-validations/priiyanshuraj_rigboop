"""Build the optional C++ scanner. Source installs can also run without a compiler."""
import os
import sys

from setuptools import Extension, setup

extensions = []
if not os.environ.get("RIGBOOP_PURE_PYTHON"):
    import pybind11

    extensions.append(Extension(
        "_rigboop_native", ["scan.cpp"], include_dirs=[pybind11.get_include()],
        language="c++", optional=True,
        extra_compile_args=(["/std:c++17", "/EHsc", "/O2"] if sys.platform == "win32"
                            else ["-std=c++17", "-O3", "-g0", "-fvisibility=hidden"]),
    ))

setup(ext_modules=extensions)
