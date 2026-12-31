#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL entities below a Verilog top with blocks of its own
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_verilog_top.v'

test.compile(verilator_flags2=[
    't/t_vhdl_verilog_top.vhdl', '-Wno-VHDLAUDIT', '-Wno-VHDLCLOCK', '-Wno-VHDLSENS',
    '-Wno-VHDLUNCHECKED'
])

test.execute()

test.passes()
