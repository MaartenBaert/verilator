#!/usr/bin/env python3
# DESCRIPTION: Verilator: --vhdl-instances and --vhdl-instances-output
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_verilog_generics.v'

flags = ['--top-module', 't', 't/t_vhdl_verilog_generics.vhdl', '--vhdl-instances-output']
made = test.obj_dir + '/made.txt'

test.compile(verilator_flags2=['--binary', *flags, made])
test.files_identical(made, test.golden_filename)
main = test.obj_dir + '/V' + test.name + '___024root__0.cpp'
with_copies = test.file_contents(main)

# The list, also one with lines that are not needed, gives the same model
test.write_wholefile(test.obj_dir + '/list.txt',
                     test.file_contents(made) + "\ncounter width=99\nkinds i=1 v=8'hff\n")
test.compile(verilator_flags2=[
    '--binary', *flags, test.obj_dir + '/used.txt', '--vhdl-instances', test.obj_dir + '/list.txt'
])
test.files_identical(test.obj_dir + '/used.txt', test.golden_filename)
if test.file_contents(main) != with_copies:
    test.error("The model differs from the one without a list")

test.execute(check_finished=True)

test.passes()
