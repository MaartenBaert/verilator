#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL components that several Verilog modules of libraries may fit
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_foreign_library_bad.vhdl'

# Not in t/, as some file systems have no names that differ only in case
libdir = test.obj_dir + '/lib'
test.mkdir_ok(libdir)
for name, module in (('Two_Names', 'Two_Names'), ('two_names', 'two_names'), ('one', 'in_both'),
                     ('other', 'in_both')):
    test.write_wholefile(libdir + '/' + name + '.v',
                         'module ' + module + ' (input a, output q); assign q = a; endmodule\n')

test.lint(verilator_flags2=[
    '--top-module', 't', '-y', libdir, libdir + '/one.v', '-work', 'other', libdir + '/other.v'
],
          fails=True,
          expect_filename=test.golden_filename)

test.passes()
