#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL message that ends the simulation before a loop would run forever
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2027 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_message_new_end.vhdl'

# A warning about a combinational loop would be an error
test.compile(verilator_flags2=[
    '--binary', '--language', 'vhdl', '--top-module', 't', '-Wno-VHDLAUDIT'
])

test.execute(fails=True, expect_filename=test.golden_filename)

test.passes()
