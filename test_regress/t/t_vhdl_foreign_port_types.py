#!/usr/bin/env python3
# DESCRIPTION: Verilator: ports of a Verilog module that are numbers or booleans in the component
#
# This file ONLY is placed under the Creative Commons Public Domain.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: CC0-1.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_foreign_port_types.vhdl'

test.compile(verilator_flags2=['t/t_vhdl_foreign_port_types.v', '--top-module', 't', '--binary'])

test.execute()

test.file_grep(test.run_log_filename, r'All checks passed')

test.passes()
