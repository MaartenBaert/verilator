#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL processes that read the signals they drive, and events at time zero
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_process_reads.vhdl'

test.compile(verilator_flags2=[
    '--language', 'vhdl', '--top-module', 't', '--binary', '-Wno-UNOPTFLAT', '-Wno-VHDLAUDIT',
    '-Wno-VHDLCLOCK', '-Wno-VHDLSENS'
])

test.execute()

test.passes()
