#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL messages that were printed before a model was saved are not new after that
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_message_new_save.vhdl'

test.compile(make_top_shell=False,
             make_main=False,
             verilator_flags2=[
                 '--exe', '--savable', '--language', 'vhdl', '--top-module', 't', '-Wno-VHDLAUDIT',
                 test.pli_filename
             ])

test.execute(expect_filename=test.golden_filename)

test.passes()
