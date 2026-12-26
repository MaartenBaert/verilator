#!/usr/bin/env python3
# DESCRIPTION: Verilator: a VHDL for loop that waits is not unrolled
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('simulator')
test.top_filename = 't/t_vhdl_for_wait.vhdl'

test.compile(verilator_flags2=['--language', 'vhdl', '--top-module', 't', '--binary'])

test.execute()

# Each body is there once
text = ''.join(
    test.file_contents(f) for f in test.glob_some(test.obj_dir + '/V' + test.name + '___024root*.cpp'))
for message in ('looped once', 'wrote once'):
    if text.count(message) != 1:
        test.error('Loop is unrolled to ' + str(text.count(message)) + ' copies: ' + message)

test.passes()
