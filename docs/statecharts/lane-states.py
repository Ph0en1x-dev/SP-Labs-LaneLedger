from pathlib import Path
from xml.sax.saxutils import escape

p=Path(__file__).resolve().parent
width,height=480,419
svgs=[f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {width} {height}"><rect width="100%" height="100%" fill="white"/>']
def strip(text,x,y,size=11,align='middle'):
 svgs.append(f'<text x="{x}" y="{y}" text-anchor="{align}" font-family="Arial,sans-serif" font-size="{size}" fill="#161616">{escape(text)}</text>')
def box(x,y,w,h,r=0):
 svgs.append(f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" fill="none" stroke="#252525" stroke-width=".8"/>')
def arrow(x1,y,x2):
 direction=1 if x2>x1 else -1
 pts=[(x1,y),(x2,y),(x2-5*direction,y-3),(x2,y),(x2-5*direction,y+3)]
 svgs.append('<polyline points="'+' '.join(f'{x},{y}' for x,y in pts)+'" fill="none" stroke="#252525" stroke-width="1"/>')
for i,(title,left,right,outgoing,back,same,ignored) in enumerate([
 ('Range · active','idle','wait','TRIGGER / запуск обраної зони','EXPIRE / прийнято ECHO або спливли 30 мс','wait: якщо ECHO ще немає, наступна перевірка через 5 мс.', 'TRIGGER у wait та EXPIRE в idle не змінюють стан.'),
 ('Climate · GPIO I²C','idle','wait','REQUEST_TEMP / успішний старт BMP','CONVERTED / читання після 7 мс','idle: помилка обміну → повідомлення з ознакою fallback.', 'У wait повторний REQUEST_TEMP, в idle пізній CONVERTED ігноруються.'),
 ('Ledger · active','idle','writing','ROUTE_RESULT або дозволене стирання','WRITE_POLL / завершення чи помилка','writing: наступна порція після перевірки стану Flash.', 'У writing новий маршрут отримує помилку; WRITE_POLL в idle ігнорується.')]):
 y=3+130*i;box(2,y,476,125,5);strip(title,240,y+18,13)
 box(15,y+34,57,45,7);box(408,y+34,57,45,7)
 strip(left,43,y+60);strip(right,436,y+60)
 arrow(72,y+45,408);strip(outgoing,240,y+40,10.5)
 arrow(408,y+73,72);strip(back,240,y+68,10.5)
 strip(same,240,y+96,10.5);strip(ignored,240,y+113,10)
strip('Початковий стан кожного AO — idle. Окремих дій entry та exit немає.',240,409,10.5)
svgs.append('</svg>');(p/'lane-states.svg').write_text('\n'.join(svgs))
