# scripts/get_ccache.py: a compile cache shared by every checkout on this PC. The lifted
# code takes about 25 CPU minutes to compile and is the same in each of them. Only for
# builds that set no launcher of their own: release and instrumented builds do not use it.
option(GT5P_CCACHE "Use third_party/ccache/ccache.exe for ordinary builds when it is there" ON)
set(ccache_launcher "")
if(GT5P_CCACHE AND NOT CMAKE_C_COMPILER_LAUNCHER AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    set(ccache_exe "${CMAKE_SOURCE_DIR}/third_party/ccache/ccache.exe")
    if(EXISTS "${ccache_exe}")
        # Paths under the checkout count relative to the build folder, so another worktree gets the same entries.
        set(ccache_launcher "${ccache_exe};base_dir=${CMAKE_SOURCE_DIR};hash_dir=false;max_size=6G")
        # ccache does not know the -clang:-MD/-MF dependency flags CMake gives clang-cl and passes
        # such a compile through uncached. /showIncludes it does cache, and Ninja reads it too.
        if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
            foreach(lang C CXX)
                set(CMAKE_DEPFILE_FLAGS_${lang} "/showIncludes")
                set(CMAKE_${lang}_DEPFILE_FORMAT msvc)
                set(CMAKE_${lang}_CL_SHOWINCLUDES_PREFIX "Note: including file: ")
            endforeach()
        endif()
        message(STATUS "Compile cache: ccache (GT5P_CCACHE=OFF to disable)")
    endif()
endif()
option(GT5P_PGO_AUTO "Use a local merged PGO profile for 01.04 when available" ON)
if(GT5P_PGO_AUTO AND GT5P_TARGET STREQUAL "BCUS98114-v104"
   AND NOT CMAKE_C_COMPILER_LAUNCHER AND NOT CMAKE_CXX_COMPILER_LAUNCHER)
    set(local_profile "${CMAKE_SOURCE_DIR}/scratch/pgo/gt5.profdata")
    if(EXISTS "${local_profile}")
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        file(SHA256 "${local_profile}" profile_hash)
        string(SUBSTRING "${profile_hash}" 0 12 profile_tag)
        set(used_profile "${CMAKE_SOURCE_DIR}/scratch/pgo/use/gt5-${profile_tag}.profdata")
        file(MAKE_DIRECTORY "${CMAKE_SOURCE_DIR}/scratch/pgo/use")
        configure_file("${local_profile}" "${used_profile}" COPYONLY)
        # Content-addressed paths make Ninja rebuild when the profile changes.
        # Keep these out of the cache: turning AUTO off restores plain compiles.
        set(CMAKE_C_COMPILER_LAUNCHER "${Python3_EXECUTABLE};${CMAKE_SOURCE_DIR}/scripts/pgo/pgocc.py;use;${used_profile}")
        list(APPEND CMAKE_C_COMPILER_LAUNCHER ${ccache_launcher})
        set(CMAKE_CXX_COMPILER_LAUNCHER "${CMAKE_C_COMPILER_LAUNCHER}")
        message(STATUS "01.04 default PGO profile: ${profile_tag} (GT5P_PGO_AUTO=OFF to disable)")
    else()
        message(STATUS "No local 01.04 PGO profile; building unprofiled (see docs/pgo.md)")
    endif()
endif()
if(ccache_launcher AND NOT CMAKE_C_COMPILER_LAUNCHER)
    set(CMAKE_C_COMPILER_LAUNCHER "${ccache_launcher}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${ccache_launcher}")
endif()
