#!/bin/bash
# before/after review renders: review.sh <tag> <blend> <mesh>
B="${BLENDER:-blender}"; R="$(git rev-parse --show-toplevel)"
O="$R/art/trials/fp_arms/renders/$1"; mkdir -p "$O"
"$B" -b "$2" --python "$R/art/trials/fp_arms/fp_review.py" -- "$O/r" SK_KeeperHands "$3" idle_empty:48:0,hold_s4:36:4,cast_book:12:0,hold_letter:36:1:letter idle_empty:48 2>&1 | grep -E "rror" -A3
cd "$O" && python -I -c "
from PIL import Image
f=['r_idle_empty_48.png','r_hold_s4_36.png','r_cast_book_12.png','r_hold_letter_36.png']
s=Image.new('RGB',(1280,720))
for i,n in enumerate(f): s.paste(Image.open(n).convert('RGB').resize((640,360)),((i%2)*640,(i//2)*360))
s.save('$1_fp.jpg',quality=88)
t=[Image.open(f'r_turn_{i:02d}.png').convert('RGB').resize((320,320)) for i in range(8)]
s=Image.new('RGB',(1280,640))
for i,im in enumerate(t): s.paste(im,((i%4)*320,(i//4)*320))
s.save('$1_turntable.jpg',quality=88)"
