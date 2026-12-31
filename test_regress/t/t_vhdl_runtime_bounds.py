#!/usr/bin/env python3
# DESCRIPTION: Verilator: bounds that are only known at run time, and operators that the source declares
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_runtime_bounds.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--binary', '-Wno-VHDLAUDIT'])

test.execute()

test.passes()
