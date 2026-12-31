#!/usr/bin/env python3
# DESCRIPTION: Verilator: Verilog Test driver/expect definition
#
# This program is free software; you can redistribute it and/or modify it
# under the terms of either the GNU Lesser General Public License Version 3
# or the Perl Artistic License Version 2.0.
# SPDX-FileCopyrightText: 2026 Wilson Snyder
# SPDX-License-Identifier: LGPL-3.0-only OR Artistic-2.0

import vltest_bootstrap

test.scenarios('vlt')
test.top_filename = test.obj_dir + "/t_vhdl_audit_lanes.vhdl"

# One process that drives many buses, whose bits the audit follows only once
LANES = 1000


def gen(filename):
    with open(filename, 'w', encoding="utf8") as fh:
        fh.write("library ieee;\nuse ieee.std_logic_1164.all;\n")
        fh.write("entity t is\n  port (en : in std_logic")
        for i in range(LANES):
            fh.write(f";\n    a{i}, b{i} : in std_logic_vector(31 downto 0)")
            fh.write(f";\n    q{i} : out std_logic_vector(31 downto 0)")
        fh.write(");\nend;\narchitecture a of t is\n")
        for i in range(LANES):
            fh.write(f"  signal s{i} : std_logic_vector(31 downto 0);\n")
        fh.write("begin\n  process (all) begin\n")
        for i in range(LANES):
            fh.write(f"    s{i} <= (others => 'Z');\n")
        fh.write("    if en = '1' then\n")
        for i in range(LANES):
            fh.write(f"      s{i} <= a{i};\n")
        fh.write("    end if;\n  end process;\n")
        for i in range(LANES):
            fh.write(f"  s{i} <= b{i} when en = '0' else (others => 'Z');\n")
            fh.write(f"  q{i} <= s{i};\n")
        fh.write("end;\n")


gen(test.top_filename)

test.lint(verilator_flags2=['--language', 'vhdl', '--top-module', 't'])

test.passes()
