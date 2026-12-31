#!/usr/bin/env python3
# DESCRIPTION: Verilator: initial values of VHDL latches whose output may come back through Verilog
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_foreign_latch.v'

test.compile(verilator_flags2=[
    't/t_vhdl_foreign_latch.vhdl', '--top-module', 't', '--binary', '-Wno-LATCH', '-Wno-UNOPTFLAT',
    '-Wno-VHDLAUDIT'
])

test.execute()

test.passes()
