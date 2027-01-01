#!/usr/bin/env python3
# DESCRIPTION: Verilator: VHDL indexes out of range at run time
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

# With threads, modules that report at the same time do so in another order
test.scenarios('vlt')
test.top_filename = 't/t_vhdl_runtime_check.vhdl'

test.compile(verilator_flags2=[
    '--language', 'vhdl', '--binary', '--runtime-check-index', '--debug-check', '-Wno-SELRANGE'
])

test.execute(all_run_flags=['+verilator+quiet'], expect_filename=test.golden_filename)

# Without the option there is nothing left of it
off_dir = test.obj_dir + '/off'
test.mkdir_ok(off_dir)
test.run(logfile=off_dir + '/verilator.log',
         cmd=[
             os.environ['VERILATOR_ROOT'] + '/bin/verilator', '--language', 'vhdl', '--cc', '--main',
             '--timing', '--top-module', 't', '-Mdir', off_dir, '-Wno-SELRANGE', test.top_filename
         ],
         verilator_run=True)
for filename in test.glob_some(off_dir + '/*.cpp'):
    test.file_grep_not(filename, r'Vcheck|out of range')

# Coverage has the same lines and signals with the checks. An 'elsif' with a check before its
# condition is an 'if' in an 'else', at the same place.
points = []
for flags in ([], ['--runtime-checks']):
    cov_dir = test.obj_dir + '/cov' + str(len(flags))
    test.mkdir_ok(cov_dir)
    test.run(logfile=cov_dir + '/verilator.log',
             cmd=[
                 os.environ['VERILATOR_ROOT'] + '/bin/verilator', '--language', 'vhdl', '--cc',
                 '--timing', '--coverage', '--top-module', 't', '-Mdir', cov_dir, '-Wno-SELRANGE',
                 *flags, test.top_filename
             ],
             verilator_run=True)
    places = set()
    for filename in test.glob_some(cov_dir + '/*.cpp'):
        places.update(
            re.findall(r'(__vlCover\w+)\(.*\.vhdl", (\d+), (\d+), ("[^"]*", "v_(?:line|toggle))',
                       test.file_contents(filename)))
    points.append(places)
if not points[0] or points[0] != points[1]:
    test.error(f'Coverage only without or with checks: {points[0] ^ points[1]}')

# They are on and off like assertions
test.execute(all_run_flags=['+verilator+noassert'], logfile=test.obj_dir + '/noassert.log')
test.file_grep_not(test.obj_dir + '/noassert.log', r'Warning')

test.passes()
