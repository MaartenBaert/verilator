#!/usr/bin/env python3
# DESCRIPTION: Verilator: binds to an entity of which Verilog sets the generics
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')

test.compile(verilator_flags2=['--binary', '--timescale', '1ns/1ps', '--top-module', 't', 't/t_vhdl_verilog_generics_bind.vhdl'])

test.execute(check_finished=True)

test.passes()
