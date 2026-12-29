"""UI preview with simulated API responses. This does not emulate ESP32 hardware."""
import datetime as dt
import argparse
import json
import pathlib
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = pathlib.Path(__file__).resolve().parents[1] / 'main' / 'web'
started = time.monotonic()
anchor = 1767225600000
source, generation = 'boot', 0
config = {'ssid': 'ESP32_SYNC', 'password_set': False, 'applying': False,
          'led_duration_ms': 300}
led_cycle, led_active_ms = -1, 300


def preview_led(elapsed):
    global led_cycle, led_active_ms
    cycle = elapsed // 1000
    if cycle != led_cycle:
        led_cycle, led_active_ms = cycle, config['led_duration_ms']
    return {'pin': 8, 'on': elapsed % 1000 < led_active_ms,
            'duration_ms': config['led_duration_ms']}


def sentence(body):
    checksum = 0
    for char in body:
        checksum ^= ord(char)
    return f'${body}*{checksum:02X}\r\n'


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def send(self, data, code=200, content_type='application/json'):
        if isinstance(data, dict):
            data = json.dumps(data).encode()
        self.send_response(code)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == '/api/config':
            return self.send(config)
        if self.path == '/api/status':
            elapsed = int((time.monotonic() - started) * 1000)
            utc_ms = anchor + elapsed
            cycle, phase = divmod(elapsed, 1000)
            mid_seq = max(0, cycle + (phase >= 20))
            seeker_seq = max(0, cycle + (phase >= 5))
            pps_sec = utc_ms // 1000
            mid_sec = pps_sec - (phase < 20)
            seeker_sec = pps_sec - (phase < 5)
            zda = dt.datetime.fromtimestamp(seeker_sec, dt.timezone.utc)
            packet = sentence(f'GPZDA,{zda:%H%M%S}.00,{zda:%d,%m,%Y},00,00')
            stamp = dt.datetime.fromtimestamp(mid_sec, dt.timezone.utc)
            body = f'GPRMC,{stamp:%H%M%S}.000,A,0000.0000,N,00000.0000,E,0.00,0.00,{stamp:%d%m%y},,,A'
            return self.send({'utc_ms': utc_ms, 'uptime_ms': elapsed, 'running': True,
                'time_pending': False, 'time_source': source, 'generation': generation,
                'calibration_count': generation,
                'led': preview_led(elapsed),
                'gemini_trigger': {'enabled': True, 'pin': 10, 'period_us': 100000,
                    'high_us': 1000, 'high': phase % 100 < 1,
                    'count': cycle * 10 + phase // 100 + 1, 'pps_sequence': cycle + 1,
                    'pulse_index': phase // 100, 'generation': generation},
                'pps': {'sequence': cycle + 1, 'utc_ms': utc_ms // 1000 * 1000,
                        'high': elapsed % 1000 < 100, 'pins': [4, 6]},
                'uart': {'protocol': 'GPRMC', 'sequence': mid_seq, 'utc_ms': mid_sec * 1000,
                         'count': max(0, cycle + (phase >= 93)), 'tx_delay_us': 20000,
                         'last_sentence': sentence(body) if mid_seq else '',
                         'pins': [7], 'pps_pin': 6, 'pps_high_us': 100000, 'pps_high': phase < 100, 'baud': 9600, 'target_delay_us': 20000,
                         'dropped': 0, 'queue_drops': 0, 'tx_errors': 0, 'generation': generation},
                'seeker_uart': {'enabled': True, 'protocol': 'GPZDA', 'sequence': seeker_seq,
                         'sec': seeker_sec, 'nsec': 0, 'packet_size': 38,
                         'count': max(0, cycle + (phase >= 45)), 'tx_delay_us': 5000,
                         'last_sentence': packet if seeker_seq else '',
                         'pins': [5], 'pps_pin': 4, 'baud': 9600, 'target_delay_us': 5000,
                         'pps_high_us': 5000, 'pps_high': phase < 5,
                         'dropped': 0, 'queue_drops': 0, 'tx_errors': 0, 'generation': generation},
                'counters': {'dropped': 0, 'queue_drops': 0, 'timer_faults': 0,
                             'tx_errors': 0, 'max_alarm_late_us': 8},
                'ap_applying': False, 'ap_error': 'ESP_OK'})
        path = ROOT / ('index.html' if self.path == '/' else self.path.lstrip('/'))
        if path.parent != ROOT or not path.is_file():
            return self.send(b'Not found', 404, 'text/plain')
        mime = {'.html': 'text/html', '.css': 'text/css', '.js': 'application/javascript'}
        return self.send(path.read_bytes(), content_type=mime[path.suffix] + '; charset=utf-8')

    def do_POST(self):
        global anchor, source, generation
        data = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        if self.path == '/api/time':
            anchor = data['utc_ms'] - int((time.monotonic() - started) * 1000)
            source = data['source']
            generation += 1
            return self.send({'message': '预览：校时已应用（模拟数据，未连接硬件）'}, 202)
        if self.path == '/api/config':
            config['ssid'] = data['ssid']
            if data['password_action'] != 'keep':
                config['password_set'] = data['password_action'] == 'replace'
            return self.send({'message': '预览：Wi-Fi 设置已应用（仅内存，不修改实际网络）'}, 202)
        if self.path == '/api/led':
            value = data.get('led_duration_ms') if isinstance(data, dict) else None
            if type(value) is not int or not 0 <= value <= 999 or len(data) != 1:
                return self.send({'message': '亮灯时长需为 0–999 的整数毫秒，0 表示关闭'}, 400)
            preview_led(int((time.monotonic() - started) * 1000))
            config['led_duration_ms'] = value
            return self.send({'led_duration_ms': value,
                'message': '预览：已保存，从下一次 PPS 使用新时长（仅模拟，不控制硬件）'})
        self.send({'message': 'Not found'}, 404)


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--port', type=int, default=18765)
    options = parser.parse_args()
    server = ThreadingHTTPServer(('127.0.0.1', options.port), Handler)
    print(f'SIMULATED UI PREVIEW: http://127.0.0.1:{options.port}', flush=True)
    server.serve_forever()
