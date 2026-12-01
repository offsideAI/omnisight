// Direct3D 12 renderer: the one that ships. It draws a FrameScene in six
// passes, as specified in render/scene.h, on Xbox Series X|S (GDK) and on
// Windows (the development host).
//
// Xbox-only code is inside `#if defined(_GAMING_XBOX)`. That code follows the
// device and presentation model of Microsoft's public GDK samples
// (DeviceResources: D3D12XboxCreateDevice, frame events, PresentX), but it has
// not been compiled against the GDK in this repository's CI. See PLAN.md.
#pragma once

#if defined(_GAMING_XBOX_SCARLETT)
#include <d3d12_xs.h>
#include <d3dx12_xs.h>
#elif defined(_GAMING_XBOX)
#error "Only Xbox Series X|S (Scarlett) is supported"
#else
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#endif

#include <wrl/client.h>

#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "render/scene.h"

namespace omni {

struct D3D12InitParams {
  /** The window to present to. On Xbox this is the title's single HWND. */
  HWND window = nullptr;
  int width = 1920, height = 1080;
  /** Enable the debug layer when it is installed (development builds). */
  bool debugLayer = false;
};

class D3D12Renderer final : public IRenderer {
 public:
  D3D12Renderer();
  ~D3D12Renderer() override;
  D3D12Renderer(const D3D12Renderer&) = delete;
  D3D12Renderer& operator=(const D3D12Renderer&) = delete;

  bool initialize(const D3D12InitParams& params, std::string* error);
  /** The window's client area changed size (desktop only; the console output is fixed). */
  bool resize(int width, int height);
  /** Xbox process lifetime: the title must stop submitting GPU work while suspended. */
  void suspend();
  void resume();

  int width() const { return width_; }
  int height() const { return height_; }

  TextureId createTexture(int width, int height, const uint8_t* rgba) override;
  void destroyTexture(TextureId id) override;
  MeshId createMesh(const GlobeVertex* vertices, size_t vertexCount, const uint16_t* indices, size_t indexCount) override;
  void destroyMesh(MeshId id) override;
  void render(const FrameScene& scene) override;

 private:
  template <typename T>
  using ComPtr = Microsoft::WRL::ComPtr<T>;

  static constexpr int kFrameCount = 2;         // back buffers, and frames the CPU may run ahead
  static constexpr UINT kMaxTextures = 8192;    // SRV heap size
  static constexpr UINT64 kRingBytes = 24ull * 1024 * 1024;  // per-frame dynamic data

  struct Texture {
    ComPtr<ID3D12Resource> resource;
    UINT srvIndex = 0;
  };
  struct Mesh {
    ComPtr<ID3D12Resource> buffer;  // vertices, then indices
    D3D12_VERTEX_BUFFER_VIEW vertexView{};
    D3D12_INDEX_BUFFER_VIEW indexView{};
    UINT indexCount = 0;
  };
  struct PendingUpload {
    ComPtr<ID3D12Resource> staging;
    ComPtr<ID3D12Resource> destination;
    bool isTexture = false;
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> footprints;  // textures
    UINT64 bytes = 0;                                            // buffers
  };
  struct Retired {
    ComPtr<ID3D12Resource> resource;
    UINT srvIndex = UINT32_MAX;
    UINT64 fenceValue = 0;
  };
  struct FrameResources {
    ComPtr<ID3D12CommandAllocator> allocator;
    ComPtr<ID3D12Resource> ring;
    uint8_t* ringCpu = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS ringGpu = 0;
    UINT64 ringUsed = 0;
    UINT64 fenceValue = 0;
  };
  struct RingAllocation {
    uint8_t* cpu = nullptr;
    D3D12_GPU_VIRTUAL_ADDRESS gpu = 0;
  };
  enum Pipeline { kBackground, kGlobe, kLines, kSprites, kGrade, kUi, kPipelineCount };

  bool createDevice(const D3D12InitParams& params, std::string* error);
  bool createSwapChainAndTargets(std::string* error);
  bool createPipelines(std::string* error);
  void releaseTargets();
  void waitForGpu();
  void flushUploads();
  void collectGarbage();
  RingAllocation allocateRing(UINT64 bytes, UINT64 alignment);
  D3D12_CPU_DESCRIPTOR_HANDLE srvCpu(UINT index) const;
  D3D12_GPU_DESCRIPTOR_HANDLE srvGpu(UINT index) const;
  UINT allocateSrv();
  void transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after);
  ID3D12Resource* backBuffer() const;

  HWND window_ = nullptr;
  int width_ = 0, height_ = 0;
  bool suspended_ = false;

  ComPtr<ID3D12Device> device_;
  ComPtr<ID3D12CommandQueue> queue_;
  ComPtr<ID3D12GraphicsCommandList> list_;
  ComPtr<ID3D12Fence> fence_;
  HANDLE fenceEvent_ = nullptr;
  UINT64 nextFenceValue_ = 1;
  FrameResources frames_[kFrameCount];
  UINT frameIndex_ = 0;

#if defined(_GAMING_XBOX)
  D3D12XBOX_FRAME_PIPELINE_TOKEN framePipelineToken_ = D3D12XBOX_FRAME_PIPELINE_TOKEN_NULL;
#else
  ComPtr<IDXGISwapChain3> swapChain_;
#endif
  ComPtr<ID3D12Resource> backBuffers_[kFrameCount];
  ComPtr<ID3D12Resource> sceneColor_, depth_;
  ComPtr<ID3D12DescriptorHeap> rtvHeap_, dsvHeap_, srvHeap_;
  UINT rtvSize_ = 0, srvSize_ = 0;
  std::vector<UINT> freeSrv_;
  UINT nextSrv_ = 1;  // slot 0 is the scene colour target

  ComPtr<ID3D12RootSignature> rootSignature_;
  ComPtr<ID3D12PipelineState> pipelines_[kPipelineCount];

  std::unordered_map<TextureId, Texture> textures_;
  std::unordered_map<MeshId, Mesh> meshes_;
  std::vector<PendingUpload> pendingUploads_;
  std::deque<Retired> retired_;
  uint32_t nextId_ = 1;
};

}  // namespace omni
