import struct

from shader_check import (COMMENT, CONSTANT_FLOAT_REGISTER, DECLARATIONS, END, MAX_TEMPORARIES, RELATIVE_ADDRESSING,
                          constant_key, operand_positions, register_type, temporary_count)

MOV = 1
SINCOS = 37
INSTRUCTION_LENGTH_SHIFT = 24
KEEP_FLAGS_MASK = 0xF0FFFFFF
DESTINATION_ALL_COMPONENTS = 0x800F0000
IDENTITY_SWIZZLE = 0xE4 << 16
SOURCE_REGISTER_BITS = 0x70000000 | 0x1800 | RELATIVE_ADDRESSING | 0x7FF
SWIZZLE_AND_MODIFIER_BITS = 0x0FFF0000
SOURCE_PARAMETER = 0x80000000
REGISTER_IDENTITY_BITS = 0x70001800 | 0x7FF
COMPONENT_WISE = {2, 3, 4, 5, 10, 11, 12, 13, 18, 32, 88}
TEMPORARY_REGISTER = 0
SWIZZLE_BITS = 0x00FF0000
MODIFIER_BITS = 0x0F000000
DESTINATION_WITHOUT_MODIFIERS = 0xF00FFFFF


def walk_instructions(tokens):
    index = 1
    while index < len(tokens):
        opcode = tokens[index] & 0xFFFF
        if opcode == END:
            return
        length = (tokens[index] >> 16) & 0x7FFF if opcode == COMMENT else (tokens[index] >> 24) & 0xF
        yield index, opcode, length
        index += 1 + length


def first_free_temporary(tokens, instructions):
    free = 0
    for index, opcode, length in instructions:
        if opcode != COMMENT and opcode not in DECLARATIONS and length:
            operands = tokens[index + 1:index + 1 + length]
            for position, _ in operand_positions(opcode, operands):
                free = max(free, temporary_count(operands[position]))
    return free


def move_to_temporary(temporary, source_token, address_tokens):
    header = MOV | ((2 + len(address_tokens)) << INSTRUCTION_LENGTH_SHIFT)
    return [header, DESTINATION_ALL_COMPONENTS | temporary, source_token] + address_tokens


def destination_can_hold_constant(opcode, operands):
    if opcode not in COMPONENT_WISE or register_type(operands[0]) != TEMPORARY_REGISTER or operands[0] & RELATIVE_ADDRESSING:
        return False
    sources = [position for position, is_destination in operand_positions(opcode, operands) if not is_destination]
    return all(operands[position] & REGISTER_IDENTITY_BITS != operands[0] & REGISTER_IDENTITY_BITS for position in sources)


def split_constant_reads(opcode, operands, scratch):
    constants = [position for position, is_destination in operand_positions(opcode, operands)
                 if not is_destination and register_type(operands[position]) == CONSTANT_FLOAT_REGISTER]
    if not constants:
        return [], operands, scratch
    kept = constant_key(operands, constants[0])
    copies, replacements, used = [], {}, scratch
    destination_free = destination_can_hold_constant(opcode, operands)
    for position in constants:
        key = constant_key(operands, position)
        if key == kept or key in replacements:
            continue
        address = [operands[position + 1]] if key[1] is not None else []
        if used < MAX_TEMPORARIES:
            source = SOURCE_PARAMETER | (operands[position] & SOURCE_REGISTER_BITS) | IDENTITY_SWIZZLE
            copies += move_to_temporary(used, source, address)
            replacements[key] = (SOURCE_PARAMETER | used, None)
            used += 1
        elif destination_free:
            source = SOURCE_PARAMETER | (operands[position] & (SOURCE_REGISTER_BITS | SWIZZLE_BITS))
            copies += [MOV | ((2 + len(address)) << INSTRUCTION_LENGTH_SHIFT), operands[0] & DESTINATION_WITHOUT_MODIFIERS, source] + address
            replacements[key] = (SOURCE_PARAMETER | (operands[0] & REGISTER_IDENTITY_BITS), IDENTITY_SWIZZLE)
            destination_free = False
        else:
            raise ValueError(f"needs more than {MAX_TEMPORARIES} temporary registers")
    body, position = [], 0
    while position < len(operands):
        key = constant_key(operands, position) if position in constants else None
        if key in replacements:
            body.append(replacement_token(*replacements[key], operands[position]))
            position += 2 if operands[position] & RELATIVE_ADDRESSING else 1
        else:
            body.append(operands[position])
            position += 1
    return copies, body, used


def replacement_token(register, swizzle, original):
    swizzle = original & SWIZZLE_BITS if swizzle is None else swizzle
    return register | swizzle | (original & MODIFIER_BITS)


def separate_sincos_source(opcode, operands, scratch):
    if opcode != SINCOS or len(operands) != 2 or operands[0] & REGISTER_IDENTITY_BITS != operands[1] & REGISTER_IDENTITY_BITS:
        return [], operands, scratch
    copy = move_to_temporary(scratch, operands[1], [])
    return copy, [operands[0], SOURCE_PARAMETER | scratch], scratch + 1


def legalize(bytecode):
    tokens = list(struct.unpack(f"<{len(bytecode) // 4}I", bytecode))
    instructions = list(walk_instructions(tokens))
    base = first_free_temporary(tokens, instructions)
    rewritten = [tokens[0]]
    for index, opcode, length in instructions:
        header, operands = tokens[index], tokens[index + 1:index + 1 + length]
        if opcode == COMMENT or opcode in DECLARATIONS:
            rewritten += [header] + operands
            continue
        copies, operands, used = split_constant_reads(opcode, operands, base)
        sincos_copy, operands, used = separate_sincos_source(opcode, operands, used)
        if used > MAX_TEMPORARIES:
            raise ValueError(f"needs {used} temporary registers, the limit is {MAX_TEMPORARIES}")
        rewritten += copies + sincos_copy + [(header & KEEP_FLAGS_MASK) | (len(operands) << INSTRUCTION_LENGTH_SHIFT)] + operands
    rewritten.append(END)
    return struct.pack(f"<{len(rewritten)}I", *rewritten)
