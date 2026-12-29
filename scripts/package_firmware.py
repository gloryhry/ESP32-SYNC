"""Package a completed IDF build, keeping probe and production images separate."""
import argparse
import hashlib
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

IDF_IMAGE_DIGEST = 'sha256:a9231d0697ab8f7517cc072e93b7c83e04907bfbfba80b6440d7dbbf90665cf2'


def read_json(path):
    return json.loads(path.read_text())


def write_json(path, data):
    path.write_text(json.dumps(data, indent=2) + '\n')


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def package(build, dest, diagnostic, board):
    args = read_json(build / 'flasher_args.json')
    project = read_json(build / 'project_description.json')
    config = read_json(build / 'config/sdkconfig.json')
    power = config.get('SYNC_WIFI_TX_POWER_QDBM')
    # An old cached build must not acquire a manifest claiming the new policy.
    # Validate everything before creating or changing any distribution files.
    if type(power) is not int or not 8 <= power <= 80:
        raise ValueError('Compiled SYNC_WIFI_TX_POWER_QDBM missing/invalid; rebuild firmware first')
    compiled = [name for name in ('core', 'supermini') if config.get('SYNC_BOARD_' + name.upper())]
    if compiled != [board]:
        raise ValueError('Compiled board does not match selected board')
    expected = 'esp32_sync_ap_probe' if diagnostic else 'esp32_sync'
    if project['project_name'] != expected or project['target'] != 'esp32c3':
        raise ValueError(f'Expected {expected} for esp32c3; check build directory and --diagnostic')
    if args['extra_esptool_args']['chip'] != project['target']:
        raise ValueError('Flash target differs from project target')
    if diagnostic and dest.resolve() == pathlib.Path('dist').resolve():
        raise ValueError('Diagnostic output must not overwrite production dist')
    if (dest / 'manifest.json').exists():
        existing = read_json(dest / 'manifest.json')
        if existing.get('board') != board:
            raise ValueError('Output directory contains a different board or legacy package')
        if existing['project'] != expected:
            raise ValueError('Output directory contains a different firmware project')

    flash_settings = args['flash_settings']
    flash_options = []
    for key in ('flash_mode', 'flash_size', 'flash_freq'):
        flash_options.extend(['--' + key, flash_settings[key]])
    sources = [(offset, build / name) for offset, name in args['flash_files'].items()]
    if not sources or len({source.name for _, source in sources}) != len(sources):
        raise ValueError('Empty flash files or duplicate output names')
    for _, source in sources:
        if not source.is_file():
            raise ValueError(f'Missing flash image: {source}')
    if not diagnostic and not (build / 'pps-disassembly.txt').is_file():
        raise ValueError('Missing PPS/IRAM report; run scripts/check_iram.py first')

    merged_name = 'esp32-sync-ap-probe-merged.bin' if diagnostic else 'esp32-sync-merged.bin'
    manifest = {
        'board': board, 'project': project['project_name'], 'version': project['project_version'],
        'target': project['target'], 'idf': 'v5.5.5', 'idf_image_digest': IDF_IMAGE_DIGEST,
        'profile': 'ap-probe' if diagnostic else 'production',
        'wifi_tx_power_requested_qdbm': power,
        'flash_settings': flash_settings, 'hardware_acceptance': 'NOT_RUN', 'files': []
    }
    dest.parent.mkdir(parents=True, exist_ok=True)
    # A failed merge must leave the old package intact, including its manifest.
    with tempfile.TemporaryDirectory(prefix='.firmware-', dir=dest.parent) as temporary:
        stage = pathlib.Path(temporary)
        merge = [sys.executable, '-m', 'esptool', '--chip', project['target'], 'merge_bin',
                 '-o', str(stage / merged_name), *flash_options]
        for offset, source in sources:
            output = stage / source.name
            shutil.copy2(source, output)
            manifest['files'].append({'file': output.name, 'offset': offset, 'sha256': sha256(output)})
            merge.extend([offset, str(output)])
        subprocess.run(merge, check=True)
        manifest['files'].append({'file': merged_name, 'offset': '0x0',
                                  'sha256': sha256(stage / merged_name), 'overwrites_nvs': True})
        if not diagnostic:
            shutil.copy2(build / 'pps-disassembly.txt', stage / 'pps-disassembly.txt')
        shutil.copy2(build / 'config/sdkconfig.json', stage / 'sdkconfig.json')
        args['flash_files'] = {offset: source.name for offset, source in sources}
        for value in args.values():
            if isinstance(value, dict) and isinstance(value.get('file'), str):
                value['file'] = pathlib.Path(value['file']).name
        write_json(stage / 'flasher_args.json', args)
        (stage / 'flash_args').write_text(' '.join(flash_options) + '\n' +
            '\n'.join(f'{offset} {name}' for offset, name in args['flash_files'].items()) + '\n')
        write_json(stage / 'manifest.json', manifest)
        dest.mkdir(parents=True, exist_ok=True)
        for source in stage.iterdir():
            if source.name != 'manifest.json':
                os.replace(source, dest / source.name)
        os.replace(stage / 'manifest.json', dest / 'manifest.json')
    (dest / 'build-flasher-args.json').unlink(missing_ok=True)
    print(f'Firmware packaged in {dest.resolve()} (physical acceptance not yet run).')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--board', choices=['core', 'supermini'], required=True)
    parser.add_argument('--diagnostic', action='store_true', help='Package the independent SoftAP probe')
    parser.add_argument('--build-dir', type=pathlib.Path)
    parser.add_argument('--output-dir', type=pathlib.Path)
    options = parser.parse_args()
    profile = 'ap-probe' if options.diagnostic else 'production'
    build = options.build_dir or pathlib.Path(f'build-{options.board}', profile)
    dest = options.output_dir or pathlib.Path('dist', options.board, profile)
    try:
        package(build, dest, options.diagnostic, options.board)
    except (KeyError, ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f'Packaging failed: {error}\n')


if __name__ == '__main__':
    main()
