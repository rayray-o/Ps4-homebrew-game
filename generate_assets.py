import wave, math, json, struct, zlib, os, random
os.makedirs('assets', exist_ok=True); os.makedirs('sce_sys', exist_ok=True)
random.seed(7); SR = 48000; BEAT = 22500  # 128 BPM
def bar(root):
    out = bytearray()
    for i in range(BEAT * 4):
        b = i % BEAT; t = b / SR; e = i % (BEAT // 2) / SR
        kick = math.sin(2*math.pi*(50*t + 3*(1-math.exp(-30*t)))) * math.exp(-9*t)
        snare = random.uniform(-1, 1) * math.exp(-18*t) if (i // BEAT) % 2 else 0
        hat = random.uniform(-1, 1) * math.exp(-90*e)
        bass = ((i * root / SR) % 1 - .5) * min(1, t*8)
        arp = math.sin(2*math.pi*root*(4, 6, 8, 6)[i*4//BEAT % 4]*i/SR) * math.exp(-12*(i % (BEAT//4))/SR)
        m = .45*kick + .2*snare + .08*hat + .25*bass
        out += struct.pack('<hh', int(20000*(m + .15*arp)), int(20000*(m + .1*arp)))
    return bytes(out)
bars = [bar(f) for f in (55, 43.65, 65.41, 49)]
with wave.open('assets/track1.wav', 'wb') as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(SR)
    w.writeframes(b''.join(bars[i % 4] for i in range(48)))  # 90 s
notes = []
for n in range(8, 188):
    c = n % 2
    notes.append(dict(time_ms=n*BEAT//48, lane=c*2 + random.randint(0, 1), row=random.randint(0, 2),
        color=('RED', 'BLUE')[c], direction=random.choice(('UP', 'DOWN', 'LEFT', 'RIGHT', 'ANY', 'ANY'))))
with open('assets/beatmap.json', 'w') as f:
    f.write('[\n' + ',\n'.join(json.dumps(x, separators=(',', ':')) for x in notes) + '\n]\n')
def png(path, w, h):
    def chunk(k, d): return struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            a = abs((x - w*.3) - (h - y)*.4) < h*.025
            b = abs((w*.7 - x) - (h - y)*.4) < h*.025
            rows += bytes((255, 30, 80) if a else (30, 180, 255) if b else (12, 6, 20 + 60*y//h))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
        + chunk(b'IDAT', zlib.compress(bytes(rows))) + chunk(b'IEND', b''))
png('sce_sys/icon0.png', 512, 512); png('sce_sys/pic1.png', 1920, 1080)
