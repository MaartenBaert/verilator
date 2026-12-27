#!/usr/bin/env python3
# DESCRIPTION: Verilator: Warnings where VHDL may simulate unlike the synthesized logic
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_synth_timing.vhdl'

test.lint(verilator_flags2=[
    '--language', 'vhdl', '--top-module', 't', '-Wwarn-VHDLSENS', '-Wwarn-VHDLCLOCK',
    '-Wwarn-VHDLAUDIT', '--vhdl-synth-timing'
],
          fails=True,
          expect_filename=test.golden_filename)

test.passes()
