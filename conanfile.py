import os
import re

from conan import ConanFile
from conan.errors import ConanInvalidConfiguration
from conan.tools.build import check_min_cppstd
from conan.tools.cmake import CMake, CMakeDeps, CMakeToolchain, cmake_layout
from conan.tools.files import copy, load


class KiConan(ConanFile):
    name = "ki"
    description = "chi-style router and Go net/http-style HTTP server for C++23 coroutines"
    license = "MPL-2.0"
    topics = ("http", "router", "coroutines", "asio")
    package_type = "library"
    settings = "os", "arch", "compiler", "build_type"
    options = {"shared": [True, False], "fPIC": [True, False]}
    default_options = {"shared": False, "fPIC": True}
    exports_sources = (
        "CMakeLists.txt", ".clang-tidy", "cmake/*", "ki/*", "tests/*", "!tests/consumer/*", "LICENSE*")
    test_package_folder = "tests/consumer"

    def set_version(self):
        cmakelists = load(self, os.path.join(self.recipe_folder, "CMakeLists.txt"))
        self.version = re.search(r"project\(\s*\w+\s+VERSION\s+(\S+)", cmakelists).group(1)

    def config_options(self):
        if self.settings.os == "Windows":
            del self.options.fPIC

    def configure(self):
        if self.options.shared:
            self.options.rm_safe("fPIC")

    def layout(self):
        cmake_layout(self, generator="Ninja")

    def requirements(self):
        self.requires("asio/1.38.2", transitive_headers=True)
        self.requires("llhttp/9.3.0")
        self.requires("re2/20251105")

    def build_requirements(self):
        self.test_requires("catch2/3.16.1")

    def validate(self):
        check_min_cppstd(self, 23)
        if self.settings.os == "Windows" and self.options.shared:
            raise ConanInvalidConfiguration("ki supports only static libraries on Windows")

    def _skip_tests(self):
        return self.conf.get("tools.build:skip_test", default=False, check_type=bool)

    def generate(self):
        CMakeDeps(self).generate()
        tc = CMakeToolchain(self, generator="Ninja")  # the one generator that builds modules here
        tc.cache_variables["KI_BUILD_TESTS"] = not self._skip_tests()
        # user.project:werror and user.project:clang_tidy are this project's own switches, named without the
        # package so the CI workflow is the same as the moderncpp template's.
        tc.cache_variables["KI_WARNINGS_AS_ERRORS"] = self.conf.get(
            "user.project:werror", default=False, check_type=bool)
        tc.cache_variables["KI_CLANG_TIDY"] = self.conf.get(
            "user.project:clang_tidy", default=False, check_type=bool)
        tc.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()
        if not self._skip_tests():
            cmake.test()

    def package(self):
        copy(self, "LICENSE*", self.source_folder, os.path.join(self.package_folder, "licenses"))
        CMake(self).install()

    def package_info(self):
        # The config files Conan generates cannot describe modules, so consumers use the ones ki installs.
        self.cpp_info.set_property("cmake_find_mode", "none")
        self.cpp_info.builddirs = [os.path.join("lib", "cmake", "ki")]
        # For the run environment, and for consumers that do not use CMake to find the libraries.
        self.cpp_info.libs = ["ki_test", "ki_access_log", "ki_log", "ki", "ki_http", "ki_asio"]
