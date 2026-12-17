# brain_folders.cmake — the brain folders under a brains/ folder.
#
# A brain is every folder that holds an init.lua or an opt/init.lua. No list
# names them: a brain folder that a merge adds ships with the next build and
# is in its table of shipped files (brain_shipped_table.cmake). Included by
# copy_brains.cmake, brain_shipped_table.cmake and the top CMakeLists.txt.

# The brain files that do not ship: *.md notes, and the test scripts a brain
# keeps for its own tests (test_*.lua in any folder, any case, and every file
# in a folder named tests), which the game never loads. A path relative to a
# brain folder matches it. The copy steps, the table of shipped files and
# the Bot Host's brain list (brainSyncIsLeftOutPath in src/bolo/brain_sync.c)
# all use this rule; keep them the same.
set(WINBOLO_BRAIN_NOT_SHIPPED_REGEX
    "\\.md$|(^|/)[Tt][Ee][Ss][Tt]_[^/]+\\.[Ll][Uu][Aa]$|(^|/)[Tt][Ee][Ss][Tt][Ss]/")

function(winbolo_brain_folders out dir)
    file(GLOB _inits RELATIVE "${dir}" "${dir}/*/init.lua" "${dir}/*/opt/init.lua")
    set(_brains "")
    foreach(_i IN LISTS _inits)
        string(REGEX REPLACE "/.*$" "" _b "${_i}")
        if(NOT _b MATCHES "^\\.")
            list(APPEND _brains "${_b}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _brains)
    list(SORT _brains)
    set(${out} "${_brains}" PARENT_SCOPE)
endfunction()
