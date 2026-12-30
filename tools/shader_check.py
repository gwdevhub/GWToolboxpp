#!/usr/bin/env python3
"""Fail the build on compiled shaders that vkd3d accepts but Microsoft's compiler would not produce.

    shader_check.py <compiled header> <hlsl source>
"""

import os
import re
import struct
import sys

PIXEL_SHADER_3_0 = 0xFFFF0300
VERTEX_SHADER_3_0 = 0xFFFE0300
MAX_PIXEL_INSTRUCTIONS = 4096
MAX_TEMPORARIES = 32

COMMENT, END = 0xFFFE, 0xFFFF
DECLARATIONS = {31, 47, 48, 81, 82, 83}
NO_DESTINATION = {25, 26, 27, 38, 40, 41, 44, 45}
CONSTANT_FLOAT_REGISTER = 2
RELATIVE_ADDRESSING = 0x2000
MAX_CONSTANT_REGISTERS_PER_INSTRUCTION = 1
BLOCK_OPENERS = {27, 38, 40, 41}
BLOCK_CLOSERS = {29, 39, 43}
GRADIENT_INSTRUCTIONS = {66: "texld", 91: "dsx", 92: "dsy"}
REGISTER_SETS = "bics"


def read_header(path):
    with open(path, encoding="utf-8", errors="replace") as header:
        body = header.read().split("{", 1)[1].rsplit("}", 1)[0]
    body = re.sub(r"//[^\n]*|/\*.*?\*/", "", body, flags=re.S)
    return bytes(int(value, 0) & 0xFF for value in re.findall(r"-?\b(?:0x[0-9a-fA-F]+|\d+)\b", body))


def walk(bytecode):
    tokens = struct.unpack(f"<{len(bytecode) // 4}I", bytecode[:len(bytecode) // 4 * 4])
    instructions, constants, temporaries, conflicts, index = [], {}, 0, [], 1
    while index < len(tokens):
        opcode = tokens[index] & 0xFFFF
        if opcode == END:
            break
        if opcode == COMMENT:
            length = (tokens[index] >> 16) & 0x7FFF
            if length and tokens[index + 1] == int.from_bytes(b"CTAB", "little"):
                constants = read_constant_table(bytecode[(index + 2) * 4:(index + 1 + length) * 4])
        else:
            length = (tokens[index] >> 24) & 0xF
            if opcode not in DECLARATIONS:
                instructions.append(opcode)
                if length:
                    temporaries = max(temporaries, temporary_count(tokens[index + 1]))
                registers = constant_registers(opcode, tokens[index + 1:index + 1 + length])
                if len(registers) > MAX_CONSTANT_REGISTERS_PER_INSTRUCTION:
                    conflicts.append((len(instructions), registers))
        index += 1 + length
    return tokens[0], instructions, constants, temporaries, conflicts


def register_type(parameter):
    return ((parameter >> 28) & 0x7) | ((parameter >> 8) & 0x18)


def temporary_count(parameter):
    return (parameter & 0x7FF) + 1 if register_type(parameter) == 0 else 0


def operand_positions(opcode, operands):
    position = 0
    if opcode not in NO_DESTINATION and operands:
        yield 0, True
        position = 2 if operands[0] & RELATIVE_ADDRESSING else 1
    while position < len(operands):
        yield position, False
        position += 2 if operands[position] & RELATIVE_ADDRESSING and position + 1 < len(operands) else 1


def constant_key(operands, position):
    parameter = operands[position]
    relative = bool(parameter & RELATIVE_ADDRESSING) and position + 1 < len(operands)
    return parameter & 0x7FF, operands[position + 1] if relative else None


def constant_registers(opcode, operands):
    return {constant_key(operands, position) for position, is_destination in operand_positions(opcode, operands)
            if not is_destination and register_type(operands[position]) == CONSTANT_FLOAT_REGISTER}


def read_constant_table(table):
    count, info = struct.unpack_from("<II", table, 12)
    constants = {}
    for entry in range(count):
        name_offset, register_set, register = struct.unpack_from("<IHH", table, info + entry * 20)
        name = table[name_offset:table.index(b"\0", name_offset)].decode()
        constants[name] = f"{REGISTER_SETS[register_set]}{register}"
    return constants


def read_sources(path, seen):
    path = os.path.normpath(path)
    if path in seen:
        return seen
    with open(path, encoding="utf-8", errors="replace") as source:
        text = source.read()
    text = re.sub(r"/\*.*?\*/", lambda match: "\n" * match.group().count("\n"), text, flags=re.S)
    seen[path] = re.sub(r"//[^\n]*", "", text)
    for included in re.findall(r'^\s*#\s*include\s+"([^"]+)"', seen[path], flags=re.M):
        read_sources(os.path.join(os.path.dirname(path), included), seen)
    return seen


def check(bytecode, source):
    name = os.path.splitext(os.path.basename(source))[0]
    version, instructions, constants, temporaries, conflicts = walk(bytecode)
    is_pixel_shader = name.endswith("_ps")
    problems = []

    if version != (PIXEL_SHADER_3_0 if is_pixel_shader else VERTEX_SHADER_3_0):
        problems.append(f"not compiled to shader model 3.0 (version token 0x{version:08X})")

    for path, text in read_sources(source, {}).items():
        for declared, register in re.findall(r"\b(\w+)\s*(?:\[\s*\d+\s*\])?\s*:\s*register\s*\(\s*([bcis]\d+)\s*\)", text):
            if declared in constants and constants[declared] != register:
                problems.append(f"'{declared}' declares register({register}) but compiled to {constants[declared]}, "
                                f"so the toolbox would set the wrong register")
        for number, line in enumerate(text.splitlines(), 1):
            if re.search(r"(?<!&)&(?!&)|(?<!\|)\|(?!\|)|\^|~|<<|>>", line) and not line.lstrip().startswith("#"):
                problems.append(f"{os.path.basename(path)}:{number}: bitwise operators are not allowed in shader model 3")

    if is_pixel_shader and len(instructions) > MAX_PIXEL_INSTRUCTIONS:
        problems.append(f"{len(instructions)} instructions, over the limit of {MAX_PIXEL_INSTRUCTIONS}")

    if temporaries > MAX_TEMPORARIES:
        problems.append(f"{temporaries} temporary registers, over the limit of {MAX_TEMPORARIES}")

    for number, registers in conflicts[:3]:
        names = " and ".join(sorted(f"c{index}[a0]" if address is not None else f"c{index}" for index, address in registers))
        problems.append(f"instruction {number} reads {names}; Windows' Direct3D 9 refuses any instruction that reads more than one "
                        f"constant register (vkd3d does not insert the mov fxc would). Copy one into a variable the compiler "
                        f"cannot fold back into a constant, or pass it from the CPU as the one register the instruction reads")
    if len(conflicts) > 3:
        problems.append(f"{len(conflicts) - 3} more instructions read several constant registers")

    depth, gradients = 0, []
    for opcode in instructions:
        depth += (opcode in BLOCK_OPENERS) - (opcode in BLOCK_CLOSERS)
        if depth and opcode in GRADIENT_INSTRUCTIONS:
            gradients.append(GRADIENT_INSTRUCTIONS[opcode])
    if gradients:
        kinds = ", ".join(sorted(set(gradients)))
        problems.append(f"{len(gradients)} gradient instructions ({kinds}) inside a branch or loop; use tex2Dlod, "
                        f"or move the work above the branch (an early return counts as one)")
    return problems


def main():
    header, source = sys.argv[1:3]
    problems = check(read_header(header), source)
    if not problems:
        return
    os.remove(header)
    for problem in problems:
        print(f"{source}: error: {problem}", file=sys.stderr)
    sys.exit(1)


if __name__ == "__main__":
    main()
