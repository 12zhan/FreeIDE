#include "desktop_drop.h"

#if defined(_WIN32)
#include <filesystem>
#include <memory>
#include <string>
#include <utility>

#include <huxerui/windows/platform_registry.h>
#include <ole2.h>
#include <shellapi.h>

namespace folio {
namespace {

using huxerui::File;
using ReceivePaths = std::function<void(std::vector<File>)>;

FORMATETC ExplorerPaths() { return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; }

bool OffersPaths(IDataObject* source) {
  auto format = ExplorerPaths();
  return source && SUCCEEDED(source->QueryGetData(&format));
}

std::vector<File> ReadPaths(IDataObject* source) {
  auto format = ExplorerPaths();
  STGMEDIUM data{};
  if (!source || FAILED(source->GetData(&format, &data))) return {};
  struct ReleaseMedium {
    STGMEDIUM& data;
    ~ReleaseMedium() { ReleaseStgMedium(&data); }
  } release{data};
  if (data.tymed != TYMED_HGLOBAL || !data.hGlobal) return {};
  const auto drop = static_cast<HDROP>(data.hGlobal);
  const auto count = DragQueryFileW(drop, 0xffffffffU, nullptr, 0);
  std::vector<File> files;
  files.reserve(count);
  for (UINT i = 0; i < count; ++i) {
    const auto length = DragQueryFileW(drop, i, nullptr, 0);
    if (length == 0) continue;
    std::wstring path(static_cast<std::size_t>(length) + 1, L'\0');
    if (DragQueryFileW(drop, i, path.data(), length + 1) != length) continue;
    path.resize(length);
    const auto local = std::filesystem::path(path);
    if (local.is_absolute()) files.emplace_back(local.u8string());
  }
  return files;
}

class ExplorerDropTarget final : public IDropTarget {
 public:
  explicit ExplorerDropTarget(ReceivePaths receive) : receive_(std::move(receive)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** result) override {
    if (!result) return E_POINTER;
    *result = nullptr;
    if (!IsEqualIID(id, IID_IUnknown) && !IsEqualIID(id, IID_IDropTarget)) return E_NOINTERFACE;
    *result = static_cast<IDropTarget*>(this);
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
  ULONG STDMETHODCALLTYPE Release() override {
    const auto remaining = --refs_;
    if (!remaining) delete this;
    return remaining;
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* source, DWORD, POINTL, DWORD* effect) override {
    offered_ = OffersPaths(source);
    return DragOver(0, {}, effect);
  }
  HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL, DWORD* effect) override {
    if (!effect) return E_POINTER;
    *effect = offered_ ? *effect & DROPEFFECT_COPY : DROPEFFECT_NONE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE DragLeave() override {
    offered_ = false;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Drop(IDataObject* source, DWORD, POINTL, DWORD* effect) override {
    if (!effect) return E_POINTER;
    const bool accept = std::exchange(offered_, false) && (*effect & DROPEFFECT_COPY);
    *effect = DROPEFFECT_NONE;
    if (accept) {
      try {
        auto files = ReadPaths(source);
        if (!files.empty()) {
          receive_(std::move(files));
          *effect = DROPEFFECT_COPY;
        }
      } catch (...) {
        // No C++ exception may cross the OLE callback boundary.
      }
    }
    return S_OK;
  }

 private:
  ReceivePaths receive_;
  ULONG refs_ = 1;
  bool offered_ = false;
};

} // namespace

std::function<void()> InstallWindowsDrop(huxerui::WindowHandle window, ReceivePaths receive) {
  const auto hwnd = huxerui::windows::GetPlatformWindow(window);
  if (!hwnd) return {};
  // The SDK registers its own IDropTarget before mounting the application. That receiver
  // rejects batches containing a directory. Windows allows one OLE target per HWND.
  auto target = std::shared_ptr<ExplorerDropTarget>(new ExplorerDropTarget(std::move(receive)),
                                                   [](auto* object) { object->Release(); });
  std::function<void()> cleanup = [hwnd] { if (IsWindow(hwnd)) RevokeDragDrop(hwnd); };
  auto result = RegisterDragDrop(hwnd, target.get());
  if (result == DRAGDROP_E_ALREADYREGISTERED && SUCCEEDED(RevokeDragDrop(hwnd))) {
    result = RegisterDragDrop(hwnd, target.get());
  }
  return SUCCEEDED(result) ? std::move(cleanup) : std::function<void()>{};
}

bool WindowsDropCanWrite(const File& file, huxerui::FileType type) {
  const auto path = file.Path();
  const std::filesystem::path native(std::u8string_view(reinterpret_cast<const char8_t*>(path.data()), path.size()));
  const bool directory = type == huxerui::FileType::Directory;
  const DWORD access = directory ? FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY : FILE_WRITE_DATA;
  const HANDLE handle = CreateFileW(native.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, directory ? FILE_FLAG_BACKUP_SEMANTICS : 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) return false;
  CloseHandle(handle);
  return true;
}

} // namespace folio
#endif
