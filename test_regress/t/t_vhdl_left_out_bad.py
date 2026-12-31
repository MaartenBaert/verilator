#!/usr/bin/env python3
# DESCRIPTION: Verilator: an entity that was left out as the top does not seem to need it
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_left_out_bad.v'

test.lint(verilator_flags2=['--language', '1800-2023', '--top-module', 't', '-y', 't/t_vhdl_left_out_bad', 't/t_vhdl_left_out_bad.vhdl'],
          fails=True,
          expect_filename=test.golden_filename)

test.passes()
