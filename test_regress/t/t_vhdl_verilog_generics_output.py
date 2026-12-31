#!/usr/bin/env python3
# DESCRIPTION: Verilator: messages while the generics that Verilog sets are found
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')

# With copies of the process the user has to see the same as with a list in a file, where there are
# none: the status, and the output, in its order and only once

listfile = test.obj_dir + '/list.txt'
test.write_wholefile(listfile, "outer n=1\ninner n=2\ninner n=4\n")


def lint(name: str, flags: list, fails: bool) -> None:
    logs = []
    for which, more in (('copies', []), ('list', ['--vhdl-instances', listfile])):
        logs.append(test.obj_dir + '/' + name + '_' + which + '.log')
        test.run(cmd=[
            os.environ['VERILATOR_ROOT'] + '/bin/verilator', '--lint-only', '--timing', '-Mdir',
            test.obj_dir + '/' + name, '--top-module', 't', *flags, test.top_filename,
            't/t_vhdl_verilog_generics_output.vhdl', *more
        ],
                 fails=fails,
                 logfile=logs[-1],
                 verilator_run=True)
        # With -fsanitize=address: a copy does not have the threads of the original
        text = re.sub(r'==\d+==Running thread .*\n', '', test.file_contents(logs[-1]))
        test.write_wholefile(logs[-1], text)
    test.files_identical(logs[0], logs[1])
    count = len(re.findall(r'%Warning-WIDTHTRUNC', test.file_contents(logs[0])))
    if count != (0 if name in ('quiet', 'early', 'late') else 1):
        test.error(name + ": the warning is given " + str(count) + " times")


lint('quiet', ['-Wno-lint', '--quiet'], False)
lint('nofatal', ['-Wno-fatal', '--quiet'], False)
lint('jobs', ['-Wno-fatal', '--quiet', '--verilate-jobs', '2'], False)
lint('filter', ['-Wno-fatal', '--quiet', '--pipe-filter', '"python3 t/t_pipe_filter_pf.pf"'], False)
lint('fatal', [], True)
lint('early', ['+define+EARLY'], True)
lint('late', ['+define+LATE'], True)

test.passes()
