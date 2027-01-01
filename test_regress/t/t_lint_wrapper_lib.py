#!/usr/bin/env python3
# DESCRIPTION: Verilator: no warnings about the wrappers of libraries
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

# The driver turns our warnings off in tests that are not called t_lint
test.scenarios('vlt')
test.top_filename = 't/t_lint_wrapper.v'

flags = ['--binary', '-DWRAPPERS']
for name in ('seq', 'seq_default', 'both', 'comb', 'comb_default'):
    lib_dir = test.obj_dir + '/' + name
    test.mkdir_ok(lib_dir)
    test.run(logfile=lib_dir + '/verilator.log',
             cmd=[
                 'perl', os.environ['VERILATOR_ROOT'] + '/bin/verilator', '--cc', '--build',
                 '--Mdir', lib_dir, '--prefix', 'Vlib_' + name, '--lib-create', name,
                 '--top-module', name, test.top_filename
             ],
             verilator_run=True)
    flags += [lib_dir + '/' + name + '.sv', '-LDFLAGS', name + '/lib' + name + '.a']

test.compile(verilator_flags2=flags)

test.execute(check_finished=True)

test.passes()
