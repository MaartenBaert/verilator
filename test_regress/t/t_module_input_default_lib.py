#!/usr/bin/env python3
# DESCRIPTION: Verilator: defaults of the inputs of a library
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

lib_dir = test.obj_dir + "/sub"
test.mkdir_ok(lib_dir)


def make_lib(name, *flags):
    test.run(logfile=test.obj_dir + "/" + name + ".log",
             cmd=[
                 "perl", os.environ["VERILATOR_ROOT"] + "/bin/verilator", "--cc", "--Mdir", lib_dir,
                 "--prefix", "V" + name, "--lib-create", name, "--top-module", "sub",
                 "-Wno-SYMRSVDWORD", "-DSUB", *flags, test.top_filename
             ],
             verilator_run=True)


# The names of the ports of this one are others in the wrapper
make_lib("named", "--emit-accessors", "-Wno-PINMISSING")
test.file_grep_count(lib_dir + "/named.sv", r"^ +=", 21)

make_lib("libsub", "--build", "-Wno-fatal")
# What the wrapper cannot have
for port in ("a", "str", "inf"):
    test.file_grep(test.obj_dir + "/libsub.log", r"%Warning-PINMISSING: .*Default of '" + port + "'")
test.file_grep_count(test.obj_dir + "/libsub.log", r"PINMISSING: ", 3)

test.compile(verilator_flags2=[
    "--binary", "-DLIB", lib_dir + "/libsub.sv", "-LDFLAGS", "sub/liblibsub.a"
])

test.execute(check_finished=True)

test.passes()
