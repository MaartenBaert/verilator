#!/usr/bin/env python3
# DESCRIPTION: Verilator: the run-time checks of VHDL change no message and no process
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = 't/t_vhdl_runtime_check_same.vhdl'

lines = []
for top in ('enables', 'reset', 'load', 'calls', 'keeps', 'copies', 'linted', 'divides'):
    results = []
    for flags in ([], ['--runtime-check-index'], ['--runtime-check-resize'], ['--runtime-checks']):
        out_dir = test.obj_dir + '/' + top + '-'.join(flags)
        test.mkdir_ok(out_dir)
        test.run(logfile=out_dir + '/verilator.log',
                 cmd=[
                     os.environ['VERILATOR_ROOT'] + '/bin/verilator', '--language', 'vhdl', '--cc',
                     '--no-skip-identical', '-Wall', '-Wno-fatal', '--top-module', top, '-Mdir',
                     out_dir, *flags, test.top_filename
                 ],
                 verilator_run=True)
        messages = re.findall(r'^%(.*)', test.file_contents(out_dir + '/verilator.log'), re.M)
        events = set()  # What the processes wait for
        for filename in test.glob_some(out_dir + '/*.cpp'):
            events.update(re.findall(r'is active: (@\(.*?\))\\n', test.file_contents(filename)))
        results.append([m for m in messages if not m.startswith('Warning: ')] + sorted(events))
    for result in results[1:]:
        if result != results[0]:
            test.error(f'{top} differs with checks: {set(result) ^ set(results[0])}')
    lines += [top] + ['  ' + line for line in results[0]]

test.write_wholefile(test.obj_dir + '/all.log', '\n'.join(lines) + '\n')
test.files_identical(test.obj_dir + '/all.log', test.golden_filename)

test.passes()
