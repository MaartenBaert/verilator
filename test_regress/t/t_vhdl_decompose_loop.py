#!/usr/bin/env python3
# DESCRIPTION: Verilator: no combinational loop through a record or an array of VHDL
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('linter')
test.top_filename = 't/t_vhdl_decompose_loop.vhdl'

# V3Dfg could also find that these are no loops, so leave it out
test.lint(verilator_flags2=['-fno-dfg', '-Wwarn-UNOPTFLAT'])

test.passes()
