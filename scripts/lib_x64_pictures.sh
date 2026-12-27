# For the scripts that take pictures of a running session, named test, into $dir/out: sets $failed if one is not as expected.
picture() {  # name, options of desktop_picture.py
    local name=$1
    shift
    if ./scripts/desktop_picture.py test "$dir/out/$name.png" "$@"; then echo "PASS  $name"; else echo "FAIL  $name"; failed=1; fi
    [[ -f $dir/out/$name.png ]] || return
    # Into the log as well, so that it alone shows what there was to see.
    python3 - "$dir/out/$name.png" "$name" <<'E' || true
import base64, io, sys, textwrap
from PIL import Image
out = io.BytesIO()
Image.open(sys.argv[1]).save(out, 'JPEG', quality=70)
print(f'[picture {sys.argv[2]}]', *textwrap.wrap(base64.b64encode(out.getvalue()).decode(), 4000), f'[end of {sys.argv[2]}]', sep='\n')
E
}
