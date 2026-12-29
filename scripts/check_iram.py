"""Check the linked binary, not just IRAM annotations in the C source."""
import json
import pathlib
import re
import subprocess
import sys

build = pathlib.Path(sys.argv[1])
elf = build / 'esp32_sync.elf'
core = json.loads((build / 'config/sdkconfig.json').read_text()).get('SYNC_BOARD_CORE')
led_mask = 4096 if core else 256
symbols = subprocess.check_output(['riscv32-esp-elf-objdump', '-t', str(elf)], text=True)
required = ['sync_pps_and_gemini_raise', 'sync_pps_lower_both', 'alarm_callback',
            'sync_core_alarm', 'fail_locked', 'gptimer_get_raw_count', 'gptimer_set_alarm_action',
            'sync_led_turn_on', 'sync_led_turn_off', 'sync_led_trigger',
            'sync_led_expire', 'sync_led_next_deadline', 'arm_next_locked',
            'sync_gemini_raise', 'sync_gemini_lower', 'sync_seeker_lower', 'sync_mid360_lower']
for name in required:
    lines = [line for line in symbols.splitlines() if line.split()[-1:] == [name]]
    assert len(lines) == 1 and '.iram' in lines[0], f'{name} is not in IRAM: {lines}'
for name in ['channel_status', 'settle_locked', 'drop_locked', 'enqueue_locked',
             'wake_tx_locked', 'record_gemini_rise_locked', 'deadline_ok_locked']:
    lines = [line for line in symbols.splitlines() if line.split()[-1:] == [name]]
    assert all('.iram' in line for line in lines), f'{name} escaped IRAM: {lines}'
report = []
for name, mask in [('sync_pps_and_gemini_raise', 1104), ('sync_pps_lower_both', 80),
        ('sync_seeker_lower', 16), ('sync_mid360_lower', 64),
        ('sync_gemini_raise', 1024), ('sync_gemini_lower', 1024),
        ('sync_led_turn_on', led_mask), ('sync_led_turn_off', led_mask)]:
    code = subprocess.check_output(['riscv32-esp-elf-objdump', '-d', f'--disassemble={name}', str(elf)], text=True)
    # One MMIO store aligns both PPS pins and Gemini slot zero atomically.
    stores = re.findall(r'\b(?:sw|sh|sb)\s', code)
    assert len(stores) == 1, f'{name}: expected exactly one store, got {len(stores)}\n{code}'
    mask_seen = re.search(rf'\bli\s+\w+,{mask}\b', code)
    if mask == 4096:
        mask_seen = re.search(r'\blui\s+\w+,0x1\b', code)
    assert mask_seen, f'{name}: missing GPIO mask {mask:#x}\n{code}'
    if name in ('sync_led_turn_on', 'sync_led_turn_off'):
        high = (name == 'sync_led_turn_on') == bool(core)
        offset = 8 if high else 12
        assert re.search(rf'\bsw\s+\w+,{offset}\(', code), f'{name}: wrong polarity: {code}'
    report.append(code)

# Inspect linked instructions and symbol references, including compiler-generated
# calls and literal/data references in project code. SDK entrypoints must be in
# IRAM/ROM, but their internal indirect dispatch and invalid-use assertion paths
# remain the SDK's contract (some assertion text is in flash in ESP-IDF 5.5.5).
table = {}
for line in symbols.splitlines():
    fields = line.split()
    if len(fields) < 5 or not re.fullmatch(r'[0-9a-fA-F]+', fields[0]):
        continue
    section = next((field for field in fields[1:] if field.startswith(('.', '*'))), None)
    if section:
        table[fields[-1]] = (int(fields[0], 16), section, 'F' in fields[1:3])
disassembly = subprocess.check_output(['riscv32-esp-elf-objdump', '-d', str(elf)], text=True)
project_symbols = subprocess.check_output([
    'riscv32-esp-elf-objdump', '-t', str(build / 'esp-idf/main/libmain.a')], text=True)
project_functions = set()
for line in project_symbols.splitlines():
    fields = line.split()
    if len(fields) >= 5 and 'F' in fields[1:3] and '*UND*' not in fields:
        project_functions.add(fields[-1])
sections = []
section_headers = subprocess.check_output(['riscv32-esp-elf-objdump', '-h', str(elf)], text=True)
for name, size, address in re.findall(r'^\s*\d+\s+(\S+)\s+([0-9a-f]+)\s+([0-9a-f]+)',
                                     section_headers, re.MULTILINE):
    sections.append((int(address, 16), int(address, 16) + int(size, 16), name))
functions = {}
current = None
for line in disassembly.splitlines():
    match = re.match(r'^([0-9a-f]+) <([^>]+)>:$', line)
    if match:
        current = match.group(2)
        functions[current] = []
    elif current:
        functions[current].append(line)

# On the pinned C3 compiler, verify the actual 32-bit W1TS preload before the
# second gpio_config() call (TX), rather than accepting a source-only check.
startup = functions['sync_output_start']
gpio_calls = [i for i, line in enumerate(startup) if '<gpio_config>' in line]
assert len(gpio_calls) == 2, 'Expected separate PPS/LED and TX GPIO configuration'
tx_setup = '\n'.join(startup[gpio_calls[0] + 1:gpio_calls[1]])
preload = re.search(
    r'\bli\s+(?P<value>\w+),160\b'
    r'(?:(?!\b(?:jal|jalr)\b).)*?\blui\s+(?P<base>\w+),0x60004\b'
    r'(?:(?!\b(?:jal|jalr)\b).)*?\bsw\s+(?P=value),8\((?P=base)\)', tx_setup, re.DOTALL)
assert preload, 'Missing 0xA0 preload to GPIO_OUT_W1TS (0x60004008) before TX enable'
report.append('TX idle preload: mask 0xA0 to GPIO_OUT_W1TS (0x60004008) before TX gpio_config: PASS')

pending = ['alarm_callback']
visited = set()
sdk_entries = set()
while pending:
    name = pending.pop()
    if name in visited:
        continue
    visited.add(name)
    for line in functions.get(name, []):
        for address, target in re.findall(r'\b([0-9a-f]+) <([^>]+)>', line):
            address = int(address, 16)
            actual_section = next((section for start, end, section in sections
                                   if start <= address < end), None)
            assert not (actual_section or '').startswith('.flash'), \
                f'{name} references flash {target}: {line}'
            base = re.split(r'[+-]0x', target)[0]
            entry = table.get(base)
            if not entry:
                continue
            _, section, is_function = entry
            if is_function and base != name:
                in_rom = section == '*ABS*' and 0x40000000 <= address < 0x40080000
                assert '.iram' in section or in_rom, f'{name} calls unsafe {target} ({section})'
                if base in project_functions:
                    pending.append(base)
                else:
                    sdk_entries.add(base)
report.append('Project ISR direct-reference closure (code and data checked):\n' + '\n'.join(sorted(visited)))
report.append('IRAM/ROM SDK entrypoints (internals/indirect dispatch/assertions not audited):\n' +
              '\n'.join(sorted(sdk_entries)))
for name in ['enqueue_locked', 'alarm_callback', 'sync_output_start']:
    if name in functions:
        report.append(f'\n{name}:\n' + '\n'.join(functions[name]))
(build / 'pps-disassembly.txt').write_text('\n'.join(report))
print(f'IRAM placement, {len(visited)} project ISR functions, {len(sdk_entries)} SDK entrypoints '
      'and single-store PPS/Gemini/LED mask checks passed; TX idle preload before enable verified.')
