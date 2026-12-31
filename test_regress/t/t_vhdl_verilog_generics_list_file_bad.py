#!/usr/bin/env python3
# DESCRIPTION: Verilator: a file of --vhdl-instances that is not there
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_verilog_generics.v'

test.lint(verilator_flags2=[
    '--top-module', 't', 't/t_vhdl_verilog_generics.vhdl', '--vhdl-instances',
    't/t_vhdl_verilog_generics_none.dat'
],
          fails=True,
          expect_filename=test.golden_filename)

test.passes()
