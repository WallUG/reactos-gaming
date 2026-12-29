#!/bin/bash
# drv.sh <build directory> <source.c> <output.sys>
# Builds one test driver with the commands that the build uses for null.sys
set -e
build=$(realpath "$1"); source=$(realpath "$2"); output=$(realpath -m "$3")
cd "$build"
compile=$(ninja -t commands drivers/base/null/CMakeFiles/null.dir/null.c.obj | tail -1)
link=$(ninja -t commands drivers/base/null/null.sys | tail -1)
object=${output%.sys}.obj
compile=${compile// -MD / }
compile=$(sed -E "s#-M[FT] [^ ]+##g; s#-o [^ ]+#-o $object#; s#-c [^ ]+#-c $source#" <<< "$compile")
link=$(sed -E "s#[^ ]*/null\.c\.obj#$object#; s#[^ ]*/null\.rc\.res##; s#[^ ]*null/null\.sys#$output#g" <<< "$link")
bash -c "$compile"
bash -c "$link"
