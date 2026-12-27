#include "icons.hpp"

#include <cstdlib>
#include <string>
#include <vector>

#include "exec.hpp"
#include "json.hpp"

namespace frt {
namespace {

constexpr const char* kIconScript = R"PY(
import sys, json, os, io, zipfile, tempfile

def all_error(msg):
    print(json.dumps({'__error__': msg}, ensure_ascii=False))
    sys.exit(0)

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


def pick_icon(apk_path):
    a = APK(apk_path)
    if not a.is_valid_APK():
        raise ValueError('not a valid APK')
    with zipfile.ZipFile(apk_path) as zf:
        names = set(zf.namelist())
        tried = set()
        best = None  # ((area, bytes), src, data)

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

        # Androguard resolves the application icon through resources.arsc,
        # which also works for resource-shrunk APKs (e.g. res/sK.webp).
        for dpi in (65533, 640, 480, 320, 240, 213, 160, 120, 0):
            try:
                p = a.get_app_icon(max_dpi=dpi)
            except Exception:
                p = None
            if not p or p not in names or p.lower().endswith('.xml'):
                continue
            try:
                consider(p, zf.read(p))
            except Exception:
                pass

        if best is None:
            stems = set()
            attr = ''
            try:
                attr = a.get_attribute_value('application', 'icon') or ''
            except Exception:
                attr = ''
            try:
                arsc = a.get_android_resources()
                if attr:
                    rid = int(str(attr).replace('@', '0x'), 16)
                    hit = arsc.get_id(a.get_package(), rid)
                    if hit:
                        stems.add(str(hit[1]))
            except Exception:
                pass
            for n in names:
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
