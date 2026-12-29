from PIL import Image
d = open('preview.raw','rb').read()
n = 640*448*4
out = Image.new('RGB', (1280, 1344))
for i in range(6):
    im = Image.frombytes('RGBA', (640,448), d[i*n:(i+1)*n]).convert('RGB')
    out.paste(im, ((i%2)*640, (i//2)*448))
out.save('preview.png')
