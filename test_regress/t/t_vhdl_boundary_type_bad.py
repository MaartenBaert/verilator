#!/usr/bin/env python3
# DESCRIPTION: Verilator: types of VHDL that Verilog cannot use, and names in a bind that it cannot tell apart
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

test.lint(verilator_flags2=['--top-module', 't', 't/t_vhdl_boundary_type_bad.vhdl'],
          fails=True,
          expect_filename=test.golden_filename)

test.passes()
