#include "icons.hpp"

#include <cstdlib>
#include <string>
#include <vector>

#include "exec.hpp"
#include "json.hpp"

namespace frt {
namespace {

constexpr const char* kIconScript = R"PY(
import sys, json, os, io, zipfile, tempfile, re

def all_error(msg):
    print(json.dumps({'__error__': msg}, ensure_ascii=False))
    sys.exit(0)

try:
    # Keep androguard 4.x / loguru debug output out of the helper output.
    from loguru import logger
    logger.remove()
except Exception:
    pass

try:
    from PIL import Image
except Exception as e:
    all_error('Pillow (python3-pil) not available: ' + str(e))

try:
    from androguard.core.apk import APK
except Exception:
    try:
        from androguard.core.bytecodes.apk import APK
    except Exception as e:
        all_error('androguard not available: ' + str(e))

try:
    # androguard 4.x moved AXMLPrinter to androguard.core.axml; 3.x uses
    # androguard.core.bytecodes.axml.
    from androguard.core.axml import AXMLPrinter
except Exception:
    try:
        from androguard.core.bytecodes.axml import AXMLPrinter
    except Exception:
        AXMLPrinter = None

try:
    from xml.sax.saxutils import quoteattr
except Exception:
    def quoteattr(s):
        return '"' + str(s).replace('&', '&amp;').replace('"', '&quot;').replace('<', '&lt;').replace('>', '&gt;') + '"'


def local_name(tag):
    s = str(tag)
    if '}' in s:
        s = s.rsplit('}', 1)[-1]
    if ':' in s:
        s = s.rsplit(':', 1)[-1]
    return s


def get_attr(el, name):
    for k, v in el.attrib.items():
        ks = str(k)
        if ks == name or ks.rsplit('}', 1)[-1] == name or ks.rsplit(':', 1)[-1] == name:
            return v
    return None


def parse_number(value, default=0.0):
    if value is None:
        return default
    m = re.search(r'-?(?:\d+(?:\.\d*)?|\.\d+)', str(value))
    if not m:
        return default
    try:
        return float(m.group(0))
    except Exception:
        return default


def color_hex_to_rgba(value):
    s = str(value).strip()
    if s.startswith('#'):
        s = s[1:]
    elif s.lower().startswith('0x'):
        s = s[2:]
    else:
        return None
    if len(s) == 3:
        s = ''.join(c * 2 for c in s)
    if len(s) == 6:
        return '#' + s.upper(), 1.0
    if len(s) == 8:
        aa = s[:2]
        try:
            alpha = int(aa, 16) / 255.0
        except Exception:
            alpha = 1.0
        return '#' + s[2:].upper(), alpha
    return None


def render_svg_to_image(svg, size):
    try:
        import cairosvg
    except Exception as e:
        raise ValueError('adaptive/vector icon requires python3-cairosvg: ' + str(e))
    png = cairosvg.svg2png(bytestring=svg.encode('utf-8'),
                           output_width=size, output_height=size)
    im = Image.open(io.BytesIO(png))
    im.load()
    return im.convert('RGBA')


def image_from_color(rgba, size):
    if not rgba:
        return None
    color, alpha = rgba
    im = Image.new('RGBA', (size, size), color)
    if alpha < 0.999:
        r, g, b, _ = im.getpixel((0, 0))
        im = Image.new('RGBA', (size, size), (r, g, b, int(round(255 * max(0.0, min(1.0, alpha))))))
    return im


def resize_cover(im, size):
    im = im.convert('RGBA')
    return im.resize((size, size), getattr(Image, 'Resampling', Image).LANCZOS)


def pick_icon(apk_path):
    a = APK(apk_path)
    if not a.is_valid_APK():
        raise ValueError('not a valid APK')
    package = a.get_package()
    arsc = a.get_android_resources()
    size = 512
    with zipfile.ZipFile(apk_path) as zf:
        names = set(zf.namelist())
        tried = set()
        best = None  # ((area, bytes), src, data)
        xml_candidates = []
        xml_errors = []

        def consider(src, data):
            nonlocal best
            if src in tried:
                return
            tried.add(src)
            try:
                im = Image.open(io.BytesIO(data))
                im.load()
                if im.width < 8 or im.height < 8:
                    return
                score = (im.width * im.height, len(data))
                if best is None or score > best[0]:
                    best = (score, src, data)
            except Exception:
                pass

        def find_entry(path):
            if not path:
                return None
            p = str(path).strip()
            if p.startswith('res/') and p in names:
                return p
            p = p.lstrip('/')
            if p in names:
                return p
            return None

        def parse_ref(value):
            if value is None:
                return None
            v = str(value).strip()
            if not v.startswith('@'):
                return None
            ref = v[1:]
            if ref.startswith('android:'):
                return None
            if '/' in ref:
                typ, name = ref.split('/', 1)
                typ = typ.lstrip('+')
                if arsc is not None:
                    try:
                        rid = arsc.get_res_id_by_key(package, typ, name)
                        if rid:
                            return rid
                    except Exception:
                        pass
                return None
            if ref.lower().startswith('0x'):
                ref = ref[2:]
            try:
                return int(ref, 16)
            except Exception:
                return None

        def resolve_values(value, depth=0):
            if value is None or depth > 6:
                return []
            v = str(value).strip()
            if not v:
                return []
            rid = parse_ref(v)
            if rid is None:
                if v.startswith('res/') or v.startswith('/res/'):
                    return [v]
                return [v]
            if arsc is None:
                return []
            out = []
            try:
                resolved = arsc.get_resolved_res_configs(rid)
            except Exception:
                resolved = []
            for item in resolved or []:
                val = item[1] if isinstance(item, tuple) and len(item) == 2 else item
                if isinstance(val, list):
                    continue
                sval = str(val).strip()
                if not sval:
                    continue
                if sval.startswith('@') and parse_ref(sval) is not None and depth < 6:
                    out.extend(resolve_values(sval, depth + 1))
                else:
                    out.append(sval)
            return out

        def resolve_color(value, depth=0):
            if value is None or depth > 6:
                return None
            v = str(value).strip()
            if not v:
                return None
            if v.startswith('#'):
                return color_hex_to_rgba(v)
            if v.lower().startswith('0x') and len(v) in (8, 9, 10):
                return color_hex_to_rgba(v)
            if v.startswith('@'):
                if v.startswith('@android:color/'):
                    name = v.rsplit('/', 1)[-1].lower()
                    known = {'white': '#FFFFFFFF', 'black': '#FF000000',
                             'transparent': '#00000000', 'red': '#FFFF0000'}
                    if name in known:
                        return color_hex_to_rgba(known[name])
                vals = resolve_values(v, depth + 1)
                for val in vals:
                    c = resolve_color(val, depth + 1)
                    if c:
                        return c
            return None

        def svg_color_attrs(el):
            fill_raw = get_attr(el, 'fillColor')
            stroke_raw = get_attr(el, 'strokeColor')
            fill = resolve_color(fill_raw)
            stroke = resolve_color(stroke_raw)
            fill_alpha = parse_number(get_attr(el, 'fillAlpha'), 1.0)
            stroke_alpha = parse_number(get_attr(el, 'strokeAlpha'), 1.0)
            attrs = []
            if fill:
                attrs.append('fill="%s"' % fill[0])
                a = fill[1] * fill_alpha
                if a < 0.999:
                    attrs.append('fill-opacity="%.4f"' % max(0.0, min(1.0, a)))
            else:
                attrs.append('fill="none"')
            if stroke:
                attrs.append('stroke="%s"' % stroke[0])
                sw = parse_number(get_attr(el, 'strokeWidth'), 0.0)
                if sw > 0:
                    attrs.append('stroke-width="%.4f"' % sw)
                a = stroke[1] * stroke_alpha
                if a < 0.999:
                    attrs.append('stroke-opacity="%.4f"' % max(0.0, min(1.0, a)))
                cap = get_attr(el, 'strokeLineCap')
                if cap:
                    attrs.append('stroke-linecap="%s"' % str(cap).lower())
                join = get_attr(el, 'strokeLineJoin')
                if join:
                    attrs.append('stroke-linejoin="%s"' % str(join).lower())
            fill_type = get_attr(el, 'fillType')
            if fill_type and str(fill_type).lower() in ('evenodd', 'even_odd'):
                attrs.append('fill-rule="evenodd"')
            return ' '.join(attrs)

        def vector_to_svg(root):
            vw = parse_number(get_attr(root, 'viewportWidth'), 0.0)
            vh = parse_number(get_attr(root, 'viewportHeight'), 0.0)
            if vw <= 0 or vh <= 0:
                vw = parse_number(get_attr(root, 'width'), 48.0) or 48.0
                vh = parse_number(get_attr(root, 'height'), 48.0) or 48.0
            parts = []

            def walk(el, transform, opacity):
                tag = local_name(el.tag)
                if tag in ('vector', 'group'):
                    tx = parse_number(get_attr(el, 'translateX'), 0.0)
                    ty = parse_number(get_attr(el, 'translateY'), 0.0)
                    sx = parse_number(get_attr(el, 'scaleX'), 1.0)
                    sy = parse_number(get_attr(el, 'scaleY'), 1.0)
                    rot = parse_number(get_attr(el, 'rotation'), 0.0)
                    px = parse_number(get_attr(el, 'pivotX'), 0.0)
                    py = parse_number(get_attr(el, 'pivotY'), 0.0)
                    op = parse_number(get_attr(el, 'alpha'), 1.0) * opacity
                    trs = []
                    if tx or ty:
                        trs.append('translate(%.4f %.4f)' % (tx, ty))
                    if rot:
                        trs.append('rotate(%.4f %.4f %.4f)' % (rot, px, py))
                    if sx != 1.0 or sy != 1.0:
                        trs.append('translate(%.4f %.4f) scale(%.4f %.4f) translate(%.4f %.4f)' %
                                   (px, py, sx, sy, -px, -py))
                    child_transform = transform
                    if trs:
                        child_transform = (transform + ' ' + ' '.join(trs)).strip()
                    gattr = ''
                    if child_transform:
                        gattr += ' transform=' + quoteattr(child_transform)
                    if op < 0.999:
                        gattr += ' opacity="%.4f"' % max(0.0, min(1.0, op))
                    if tag == 'group':
                        parts.append('<g%s>' % gattr)
                    for child in el:
                        walk(child, child_transform, op)
                    if tag == 'group':
                        parts.append('</g>')
                elif tag == 'path':
                    d = get_attr(el, 'pathData')
                    if not d:
                        return
                    op = parse_number(get_attr(el, 'alpha'), 1.0) * opacity
                    attrs = svg_color_attrs(el)
                    if op < 0.999:
                        attrs += ' opacity="%.4f"' % max(0.0, min(1.0, op))
                    parts.append('<path d=%s %s/>' % (quoteattr(str(d)), attrs))

            walk(root, '', 1.0)
            return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 %s %s">%s</svg>' %
                    (vw, vh, ''.join(parts)))

        def render_entry(entry, depth=0):
            if not entry or depth > 8:
                return None
            low = str(entry).lower()
            if low.endswith(('.png', '.webp', '.jpg', '.jpeg')):
                try:
                    im = Image.open(io.BytesIO(zf.read(entry)))
                    im.load()
                    return resize_cover(im, size)
                except Exception:
                    return None
            if not low.endswith('.xml'):
                return None
            if AXMLPrinter is None:
                xml_errors.append('cannot parse XML icon ' + str(entry) +
                                  ': androguard AXMLPrinter unavailable')
                return None
            try:
                root = AXMLPrinter(zf.read(entry)).get_xml_obj()
            except Exception as e:
                xml_errors.append(str(e))
                return None
            if root is None:
                return None
            return render_root(root, depth + 1)

        def render_drawable_value(value, depth=0):
            if value is None or depth > 8:
                return None
            v = str(value).strip()
            if not v:
                return None
            c = resolve_color(v)
            if c:
                return image_from_color(c, size)
            for resolved in resolve_values(v, depth):
                entry = find_entry(resolved)
                if entry:
                    im = render_entry(entry, depth + 1)
                    if im is not None:
                        return im
                c = resolve_color(resolved, depth + 1)
                if c:
                    return image_from_color(c, size)
            return None

        def composite_layers(layers):
            base = None
            for im in layers:
                if im is None:
                    continue
                if base is None:
                    base = Image.new('RGBA', (size, size), (0, 0, 0, 0))
                base.alpha_composite(im.convert('RGBA'))
            return base

        def render_root(root, depth=0):
            tag = local_name(root.tag)
            if tag == 'vector':
                svg = vector_to_svg(root)
                try:
                    return render_svg_to_image(svg, size)
                except Exception as e:
                    xml_errors.append(str(e))
                    return None
            if tag == 'shape':
                solid = None
                for child in root:
                    if local_name(child.tag) == 'solid':
                        solid = child
                        break
                if solid is not None:
                    return image_from_color(resolve_color(get_attr(solid, 'color')), size)
                return None
            if tag == 'adaptive-icon':
                layers = []
                for child in root:
                    ctag = local_name(child.tag)
                    ref = get_attr(child, 'drawable')
                    if not ref or ctag not in ('background', 'foreground'):
                        continue
                    im = render_drawable_value(ref, depth + 1)
                    if im is None:
                        # Never emit a partial adaptive icon (for example a
                        # background-only icon when cairosvg is missing).
                        return None
                    layers.append(im)
                if not layers:
                    return None
                return composite_layers(layers)
            if tag == 'layer-list':
                layers = []
                for child in root:
                    ref = get_attr(child, 'drawable')
                    if not ref:
                        continue
                    im = render_drawable_value(ref, depth + 1)
                    if im is None:
                        return None
                    layers.append(im)
                if not layers:
                    return None
                return composite_layers(layers)
            if tag in ('bitmap', 'nine-patch'):
                ref = get_attr(root, 'src')
                if ref:
                    return render_drawable_value(ref, depth + 1)
                return None
            # Try children for wrapper tags such as <inset> / <scale>.
            for child in root:
                ref = get_attr(child, 'drawable')
                if ref:
                    return render_drawable_value(ref, depth + 1)
            return None

        def resolve_icon_xml_paths():
            paths = list(xml_candidates)
            if not paths:
                # Resolve manifest icon attr directly.
                for tag_name in ('activity', 'application'):
                    attr = ''
                    try:
                        if tag_name == 'activity':
                            attr = a.get_attribute_value('activity', 'icon',
                                                          name=a.get_main_activity()) or ''
                        else:
                            attr = a.get_attribute_value('application', 'icon') or ''
                    except Exception:
                        attr = ''
                    if attr:
                        for val in resolve_values(attr):
                            entry = find_entry(val)
                            if entry:
                                paths.append(entry)
                        if paths:
                            break
            if not paths and arsc is not None:
                for typ, key in (('mipmap', 'ic_launcher'), ('drawable', 'ic_launcher')):
                    try:
                        rid = arsc.get_res_id_by_key(package, typ, key)
                        if not rid:
                            continue
                        for val in resolve_values('@%X' % rid):
                            entry = find_entry(val)
                            if entry:
                                paths.append(entry)
                    except Exception:
                        pass
            seen = set()
            out = []
            for p in paths:
                if p and p not in seen:
                    seen.add(p)
                    out.append(p)
            return out

        # Androguard resolves the application icon through resources.arsc,
        # which also works for resource-shrunk APKs (e.g. res/sK.webp).
        for dpi in (65533, 640, 480, 320, 240, 213, 160, 120, 0):
            try:
                p = a.get_app_icon(max_dpi=dpi)
            except Exception:
                p = None
            if not p or p not in names:
                continue
            if p.lower().endswith('.xml'):
                if p not in xml_candidates:
                    xml_candidates.append(p)
                continue
            try:
                consider(p, zf.read(p))
            except Exception:
                pass

        if best is None:
            # Fallback: adaptive icons / VectorDrawable XML layers.  These are
            # rasterized through cairosvg (optional recommended dependency).
            for entry in resolve_icon_xml_paths():
                before_errors = len(xml_errors)
                im = render_entry(entry, 0)
                if im is None:
                    if len(xml_errors) == before_errors:
                        xml_errors.append('cannot render icon XML ' + str(entry))
                    continue
                buf = io.BytesIO()
                im.save(buf, 'PNG')
                data = buf.getvalue()
                try:
                    im2 = Image.open(io.BytesIO(data))
                    im2.load()
                    best = ((im2.width * im2.height, len(data)), entry, data)
                    break
                except Exception:
                    pass

        if best is None:
            # Last resort: any raster resource whose name looks like an icon.
            stems = set()
            attr = ''
            try:
                attr = a.get_attribute_value('application', 'icon') or ''
            except Exception:
                attr = ''
            try:
                if attr:
                    rid = parse_ref(attr)
                    if rid is not None and arsc is not None:
                        hit = arsc.get_id(package, rid)
                        if hit and hit[1]:
                            stems.add(str(hit[1]))
            except Exception:
                pass
            for n in sorted(names):
                if not n.startswith('res/') or n.lower().endswith('.xml'):
                    continue
                base = os.path.basename(n)
                stem, ext = os.path.splitext(base)
                if ext.lower() not in ('.png', '.webp', '.jpg', '.jpeg'):
                    continue
                low = base.lower()
                if stems:
                    match = stem in stems
                else:
                    match = 'launcher' in low or 'icon' in low
                if not match:
                    continue
                try:
                    consider(n, zf.read(n))
                except Exception:
                    pass

        if best is None:
            if xml_errors:
                msg = xml_errors[0]
                for err in xml_errors[1:]:
                    if 'cairosvg' in err:
                        msg = err
                        break
                raise ValueError(msg)
            raise ValueError('no usable launcher icon found in APK')
        _score, src, data = best
        im = Image.open(io.BytesIO(data))
        im.load()
        return src, im


results = []
args = sys.argv[1:]
for i in range(0, len(args) - 2, 3):
    apk_path, out_path, overwrite = args[i], args[i + 1], args[i + 2] == '1'
    try:
        if os.path.exists(out_path) and not overwrite:
            results.append({'ok': True, 'skipped': True, 'out': out_path})
            continue
        src, im = pick_icon(apk_path)
        if im.mode != 'RGBA':
            im = im.convert('RGBA')
        parent = os.path.dirname(out_path) or '.'
        os.makedirs(parent, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix='.icon-', suffix='.png', dir=parent)
        os.close(fd)
        try:
            im.save(tmp, 'PNG', optimize=True)
            os.chmod(tmp, 0o644)
            os.replace(tmp, out_path)
        except Exception:
            try:
                os.unlink(tmp)
            except Exception:
                pass
            raise
        results.append({'ok': True, 'skipped': False, 'out': out_path,
                        'source': src, 'width': im.width, 'height': im.height})
    except Exception as e:
        results.append({'ok': False, 'out': out_path, 'error': str(e)})
print(json.dumps(results, ensure_ascii=False))
)PY";

}  // namespace

bool python_pil_ready(std::string* detail) {
  auto r = run_capture({"python3", "-c",
                        "import PIL; from PIL import Image; print(PIL.__version__)"});
  if (r.exit_code != 0) {
    if (detail) {
      *detail = r.err.empty() ? (r.out.empty() ? "Pillow (python3-pil) not installed" : r.out)
                              : r.err;
    }
    return false;
  }
  if (detail) *detail = r.out;
  return true;
}

bool python_cairosvg_ready(std::string* detail) {
  auto r = run_capture({"python3", "-c", "import cairosvg; print(getattr(cairosvg, '__version__', 'ok'))"});
  if (r.exit_code != 0) {
    if (detail) {
      *detail = r.err.empty() ? (r.out.empty() ? "python3-cairosvg not installed" : r.out)
                              : r.err;
    }
    return false;
  }
  if (detail) *detail = r.out;
  return true;
}

std::vector<IconOutcome> extract_apk_icons(const std::vector<IconRequest>& requests) {
  std::vector<IconOutcome> out;
  out.reserve(requests.size());
  for (const auto& req : requests) {
    IconOutcome o;
    o.out = req.out;
    out.push_back(std::move(o));
  }
  if (requests.empty()) return out;

  std::vector<std::string> argv = {"python3", "-c", kIconScript};
  for (const auto& req : requests) {
    argv.push_back(req.apk.string());
    argv.push_back(req.out.string());
    argv.push_back(req.overwrite ? "1" : "0");
  }
  auto r = run_capture(argv, {}, {{"PYTHONIOENCODING", "utf-8"}, {"PYTHONUTF8", "1"}});
  std::string err;
  Json j;
  if (r.exit_code != 0 || r.out.empty() || !json_parse(r.out, j, &err)) {
    std::string msg = r.err;
    if (msg.empty()) msg = r.out;
    if (msg.empty()) msg = "python3 exited " + std::to_string(r.exit_code);
    for (auto& o : out) o.error = msg;
    return out;
  }
  if (const Json* top = j.get("__error__")) {
    for (auto& o : out) o.error = top->as_string();
    return out;
  }
  if (!j.is_array()) {
    for (auto& o : out) o.error = "icon helper returned unexpected output";
    return out;
  }
  const auto& items = j.items();
  for (std::size_t i = 0; i < out.size(); ++i) {
    if (i >= items.size() || !items[i].is_object()) {
      out[i].error = "icon helper returned no result";
      continue;
    }
    const Json& rec = items[i];
    const Json* ok = rec.get("ok");
    out[i].ok = ok != nullptr && ok->as_bool();
    if (const Json* v = rec.get("skipped")) out[i].skipped_existing = v->as_bool();
    if (const Json* v = rec.get("source")) out[i].source = v->as_string();
    if (const Json* v = rec.get("width")) out[i].width = static_cast<int>(v->as_i64());
    if (const Json* v = rec.get("height")) out[i].height = static_cast<int>(v->as_i64());
    if (const Json* v = rec.get("error")) out[i].error = v->as_string();
    if (!out[i].ok && out[i].error.empty()) out[i].error = "icon extraction failed";
  }
  return out;
}

}  // namespace frt
