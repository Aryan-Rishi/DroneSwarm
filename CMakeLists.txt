# COMP0221 Coursework 1 node.
# The following lines of boilerplate have to be in this order for cmake to work.
cmake_minimum_required(VERSION 3.22)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# RadioLib 7.3 trips GCC 15's -Werror=overloaded-virtual (ESP-IDF 6.x); keep it a warning.
# (From Lab4 MoodleCodeUpdated/README.txt.)
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=overloaded-virtual" APPEND)
project(cw1_node)
