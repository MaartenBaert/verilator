#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL ports that a Verilog module drives
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_mixed_bus.vhdl'

# The Verilog file is first, so that the entity is no top when it is read
test.compile(verilator_flags2=['t/t_vhdl_mixed_bus.v', '--top-module', 't', '--binary'])

test.execute()

test.file_grep(test.run_log_filename, r'\*-\* All Finished \*-\*')

test.passes()
