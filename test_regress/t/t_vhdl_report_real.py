#!/usr/bin/env python3
# DESCRIPTION: Verilator: reals, times in a unit and enumerations as report text
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_report_real.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary'])

test.execute(expect=r'image 1.5 and 1.5 and 1.5\n'
             r'[^\n]*digits 1.875 -1.5 7\n'
             r'[^\n]*format    1.500\|1.5   \|1.500000e\+00\|1.5\n'
             r'[^\n]*time 1.5 ns, 1500 ps, 0.0015 us\n'
             r'[^\n]*color green')

test.passes()
