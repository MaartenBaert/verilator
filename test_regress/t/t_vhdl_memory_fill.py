#!/usr/bin/env python3
# DESCRIPTION: Verilator: initial values that repeat an element of any width
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_memory_fill.vhdl'

test.compile(verilator_flags2=[
    '--language', 'vhdl', '--binary', '--stats', '--top-module', 't', '-Wno-VHDLAUDIT', '-Wno-VHDLSENS'
])

test.execute()

# All but those of 1025 bits that are not zero, and those smaller than 64 words
test.file_grep(test.stats, r'VHDL, Large values written as one element many times\s+(\d+)', 86)

test.passes()
