#include "render/d3d12/d3d12_renderer.h"

#include <algorithm>
#include <cstring>

#include "render/d3d12/shaders.h"

#if defined(_GAMING_XBOX)
#define OMNI_IID_PPV_ARGS IID_GRAPHICS_PPV_ARGS
#else
#define OMNI_IID_PPV_ARGS IID_PPV_ARGS
#endif

namespace omni {

namespace {

constexpr DXGI_FORMAT kColorFormat = DXGI_FORMAT_R8G8B8A8_UNORM;  // gamma-space maths, as in the reference renderer
constexpr DXGI_FORMAT kDepthFormat = DXGI_FORMAT_D32_FLOAT;

/** Must match `FrameConstants` in shaders/common.hlsli, field for field. */
struct FrameConstants {
  float viewProj[16];
  float camRight[3];
  float tanHalfFovY;
  float camUp[3];
  float aspect;
  float camForward[3];
  float atmosphereStrength;
  float eyeEcef[3];
  float styleTime;
  float spaceColor[3];
  int32_t style;
  float atmosphereColor[3];
  float pad0;
  float viewport[2];
  float pad1[2];
};
static_assert(sizeof(FrameConstants) == 176, "FrameConstants must match the HLSL cbuffer layout");

/** Must match `DrawConstants` in shaders/common.hlsli: eight 32-bit root constants. */
struct DrawConstants {
  float tileOrigin[3];
  float uvScale;
  float uvOffset[2];
  float pad[2];
};
static_assert(sizeof(DrawConstants) == 32, "DrawConstants must be eight 32-bit values");

struct LineInstance {
  float a[3];
  float b[3];
  uint32_t colorA, colorB;
  float width;
};
static_assert(sizeof(LineInstance) == 36, "LineInstance must match the lines input layout");

struct SpriteInstance {
  float position[3];
  float size;
  float rotation;
  float uvRect[4];
  uint32_t color;
};
static_assert(sizeof(SpriteInstance) == 40, "SpriteInstance must match the sprites input layout");
static_assert(sizeof(UiVertex) == 20 && sizeof(GlobeVertex) == 20, "vertex structs must match their input layouts");

D3D12_HEAP_PROPERTIES heapProperties(D3D12_HEAP_TYPE type) {
  D3D12_HEAP_PROPERTIES p{};
  p.Type = type;
  p.CreationNodeMask = 1;
  p.VisibleNodeMask = 1;
  return p;
}

D3D12_RESOURCE_DESC bufferDesc(UINT64 bytes) {
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  d.Width = bytes;
  d.Height = 1;
  d.DepthOrArraySize = 1;
  d.MipLevels = 1;
  d.Format = DXGI_FORMAT_UNKNOWN;
  d.SampleDesc.Count = 1;
  d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  return d;
}

D3D12_RESOURCE_DESC textureDesc(UINT width, UINT height, UINT16 mips, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) {
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  d.Width = width;
  d.Height = height;
  d.DepthOrArraySize = 1;
  d.MipLevels = mips;
  d.Format = format;
  d.SampleDesc.Count = 1;
  d.Flags = flags;
  return d;
}

std::string hresultText(const char* what, HRESULT hr) {
  char buffer[160];
  std::snprintf(buffer, sizeof(buffer), "%s failed (HRESULT 0x%08lX)", what, static_cast<unsigned long>(hr));
  return buffer;
}

bool isPowerOfTwo(int v) { return v > 0 && (v & (v - 1)) == 0; }

/** Halve an RGBA8 image with a 2x2 box filter. */
std::vector<uint8_t> downsample(const std::vector<uint8_t>& src, int width, int height) {
  const int w = std::max(1, width / 2), h = std::max(1, height / 2);
  std::vector<uint8_t> dst(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int x0 = std::min(width - 1, x * 2), x1 = std::min(width - 1, x * 2 + 1);
      const int y0 = std::min(height - 1, y * 2), y1 = std::min(height - 1, y * 2 + 1);
      for (int c = 0; c < 4; ++c) {
        const int sum = src[(static_cast<size_t>(y0) * width + x0) * 4 + c] + src[(static_cast<size_t>(y0) * width + x1) * 4 + c] +
                        src[(static_cast<size_t>(y1) * width + x0) * 4 + c] + src[(static_cast<size_t>(y1) * width + x1) * 4 + c];
        dst[(static_cast<size_t>(y) * w + x) * 4 + c] = static_cast<uint8_t>((sum + 2) / 4);
      }
    }
  }
  return dst;
}

}  // namespace

D3D12Renderer::D3D12Renderer() = default;

D3D12Renderer::~D3D12Renderer() {
  if (device_ && queue_ && fence_) waitForGpu();
  if (fenceEvent_) CloseHandle(fenceEvent_);
}

// ---- Device and targets ----------------------------------------------------------------

bool D3D12Renderer::initialize(const D3D12InitParams& params, std::string* error) {
  window_ = params.window;
  width_ = std::max(1, params.width);
  height_ = std::max(1, params.height);
  if (!createDevice(params, error)) return false;

  HRESULT hr = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, OMNI_IID_PPV_ARGS(fence_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateFence", hr); return false; }
  fenceEvent_ = CreateEventExW(nullptr, nullptr, 0, EVENT_MODIFY_STATE | SYNCHRONIZE);
  if (!fenceEvent_) { *error = "CreateEvent failed"; return false; }

  for (FrameResources& frame : frames_) {
    hr = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, OMNI_IID_PPV_ARGS(frame.allocator.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) { *error = hresultText("CreateCommandAllocator", hr); return false; }
    const D3D12_HEAP_PROPERTIES upload = heapProperties(D3D12_HEAP_TYPE_UPLOAD);
    const D3D12_RESOURCE_DESC desc = bufferDesc(kRingBytes);
    hr = device_->CreateCommittedResource(&upload, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                          OMNI_IID_PPV_ARGS(frame.ring.ReleaseAndGetAddressOf()));
    if (FAILED(hr)) { *error = hresultText("CreateCommittedResource(ring)", hr); return false; }
    void* mapped = nullptr;
    const D3D12_RANGE noRead{0, 0};
    hr = frame.ring->Map(0, &noRead, &mapped);
    if (FAILED(hr)) { *error = hresultText("Map(ring)", hr); return false; }
    frame.ringCpu = static_cast<uint8_t*>(mapped);
    frame.ringGpu = frame.ring->GetGPUVirtualAddress();
  }

  hr = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, frames_[0].allocator.Get(), nullptr,
                                  OMNI_IID_PPV_ARGS(list_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateCommandList", hr); return false; }
  list_->Close();

  D3D12_DESCRIPTOR_HEAP_DESC heap{};
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  heap.NumDescriptors = kFrameCount + 1;
  hr = device_->CreateDescriptorHeap(&heap, OMNI_IID_PPV_ARGS(rtvHeap_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateDescriptorHeap(RTV)", hr); return false; }
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
  heap.NumDescriptors = 1;
  hr = device_->CreateDescriptorHeap(&heap, OMNI_IID_PPV_ARGS(dsvHeap_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateDescriptorHeap(DSV)", hr); return false; }
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  heap.NumDescriptors = kMaxTextures;
  heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  hr = device_->CreateDescriptorHeap(&heap, OMNI_IID_PPV_ARGS(srvHeap_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateDescriptorHeap(SRV)", hr); return false; }
  rtvSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
  srvSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

  if (!createSwapChainAndTargets(error)) return false;
  return createPipelines(error);
}

bool D3D12Renderer::createDevice(const D3D12InitParams& params, std::string* error) {
#if defined(_GAMING_XBOX)
  // As in the GDK samples' DeviceResources::CreateDeviceResources.
  D3D12XBOX_CREATE_DEVICE_PARAMETERS create{};
  create.Version = D3D12_SDK_VERSION;
  create.ProcessDebugFlags = params.debugLayer ? D3D12_PROCESS_DEBUG_FLAG_DEBUG_LAYER_ENABLED : D3D12XBOX_PROCESS_DEBUG_FLAG_NONE;
  create.GraphicsCommandQueueRingSizeBytes = static_cast<UINT>(D3D12XBOX_DEFAULT_SIZE_BYTES);
  create.GraphicsScratchMemorySizeBytes = static_cast<UINT>(D3D12XBOX_DEFAULT_SIZE_BYTES);
  create.ComputeScratchMemorySizeBytes = static_cast<UINT>(D3D12XBOX_DEFAULT_SIZE_BYTES);
  HRESULT hr = D3D12XboxCreateDevice(nullptr, &create, OMNI_IID_PPV_ARGS(device_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("D3D12XboxCreateDevice", hr); return false; }
#else
  if (params.debugLayer) {
    ComPtr<ID3D12Debug> debug;
    if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(debug.GetAddressOf())))) debug->EnableDebugLayer();
  }
  ComPtr<IDXGIFactory4> factory;
  HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateDXGIFactory2", hr); return false; }
  // Prefer the discrete GPU; skip software adapters.
  ComPtr<IDXGIAdapter1> adapter;
  ComPtr<IDXGIFactory6> factory6;
  if (SUCCEEDED(factory.As(&factory6))) {
    for (UINT i = 0; factory6->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(adapter.ReleaseAndGetAddressOf())) != DXGI_ERROR_NOT_FOUND; ++i) {
      DXGI_ADAPTER_DESC1 desc{};
      adapter->GetDesc1(&desc);
      if (!(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) &&
          SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr))) {
        break;
      }
      adapter.Reset();
    }
  }
  hr = D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(device_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("D3D12CreateDevice", hr); return false; }
#endif
  D3D12_COMMAND_QUEUE_DESC queueDesc{};
  queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  hr = device_->CreateCommandQueue(&queueDesc, OMNI_IID_PPV_ARGS(queue_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateCommandQueue", hr); return false; }
  return true;
}

bool D3D12Renderer::createSwapChainAndTargets(std::string* error) {
  HRESULT hr = S_OK;
#if defined(_GAMING_XBOX)
  // The console has no DXGI swap chain: the title owns its back buffers and
  // hands one to the system each frame with PresentX.
  for (int i = 0; i < kFrameCount; ++i) {
    const D3D12_HEAP_PROPERTIES heap = heapProperties(D3D12_HEAP_TYPE_DEFAULT);
    const D3D12_RESOURCE_DESC desc = textureDesc(static_cast<UINT>(width_), static_cast<UINT>(height_), 1, kColorFormat,
                                                 D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    D3D12_CLEAR_VALUE clear{};
    clear.Format = kColorFormat;
    hr = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_ALLOW_DISPLAY, &desc, D3D12_RESOURCE_STATE_PRESENT, &clear,
                                          OMNI_IID_PPV_ARGS(backBuffers_[i].ReleaseAndGetAddressOf()));
    if (FAILED(hr)) { *error = hresultText("CreateCommittedResource(back buffer)", hr); return false; }
  }
  // Present at 60 Hz and start the frame-event cadence.
  ComPtr<IDXGIDevice1> dxgiDevice;
  ComPtr<IDXGIAdapter> dxgiAdapter;
  ComPtr<IDXGIOutput> dxgiOutput;
  if (SUCCEEDED(device_.As(&dxgiDevice)) && SUCCEEDED(dxgiDevice->GetAdapter(dxgiAdapter.GetAddressOf())) &&
      SUCCEEDED(dxgiAdapter->EnumOutputs(0, dxgiOutput.GetAddressOf()))) {
    hr = device_->SetFrameIntervalX(dxgiOutput.Get(), D3D12XBOX_FRAME_INTERVAL_60_HZ, kFrameCount - 1u, D3D12XBOX_FRAME_INTERVAL_FLAG_NONE);
    if (FAILED(hr)) { *error = hresultText("SetFrameIntervalX", hr); return false; }
    hr = device_->ScheduleFrameEventX(D3D12XBOX_FRAME_EVENT_ORIGIN, 0u, nullptr, D3D12XBOX_SCHEDULE_FRAME_EVENT_FLAG_NONE);
    if (FAILED(hr)) { *error = hresultText("ScheduleFrameEventX", hr); return false; }
  }
#else
  if (!swapChain_) {
    ComPtr<IDXGIFactory4> factory;
    hr = CreateDXGIFactory2(0, IID_PPV_ARGS(factory.GetAddressOf()));
    if (FAILED(hr)) { *error = hresultText("CreateDXGIFactory2", hr); return false; }
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = static_cast<UINT>(width_);
    desc.Height = static_cast<UINT>(height_);
    desc.Format = kColorFormat;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = kFrameCount;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    ComPtr<IDXGISwapChain1> swapChain;
    hr = factory->CreateSwapChainForHwnd(queue_.Get(), window_, &desc, nullptr, nullptr, swapChain.GetAddressOf());
    if (FAILED(hr)) { *error = hresultText("CreateSwapChainForHwnd", hr); return false; }
    factory->MakeWindowAssociation(window_, DXGI_MWA_NO_ALT_ENTER);
    hr = swapChain.As(&swapChain_);
    if (FAILED(hr)) { *error = hresultText("IDXGISwapChain3", hr); return false; }
  }
  for (int i = 0; i < kFrameCount; ++i) {
    hr = swapChain_->GetBuffer(static_cast<UINT>(i), IID_PPV_ARGS(backBuffers_[i].ReleaseAndGetAddressOf()));
    if (FAILED(hr)) { *error = hresultText("GetBuffer", hr); return false; }
  }
  frameIndex_ = swapChain_->GetCurrentBackBufferIndex();
#endif

  D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
  for (int i = 0; i < kFrameCount; ++i) {
    device_->CreateRenderTargetView(backBuffers_[i].Get(), nullptr, rtv);
    rtv.ptr += rtvSize_;
  }

  // The 3D image is drawn off screen so the visual style can be applied to it
  // before the UI goes on top.
  const D3D12_HEAP_PROPERTIES heap = heapProperties(D3D12_HEAP_TYPE_DEFAULT);
  D3D12_RESOURCE_DESC colorDesc = textureDesc(static_cast<UINT>(width_), static_cast<UINT>(height_), 1, kColorFormat,
                                              D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
  D3D12_CLEAR_VALUE colorClear{};
  colorClear.Format = kColorFormat;
  hr = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &colorDesc, D3D12_RESOURCE_STATE_RENDER_TARGET, &colorClear,
                                        OMNI_IID_PPV_ARGS(sceneColor_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateCommittedResource(scene colour)", hr); return false; }
  device_->CreateRenderTargetView(sceneColor_.Get(), nullptr, rtv);
  device_->CreateShaderResourceView(sceneColor_.Get(), nullptr, srvCpu(0));

  D3D12_RESOURCE_DESC depthDesc = textureDesc(static_cast<UINT>(width_), static_cast<UINT>(height_), 1, kDepthFormat,
                                              D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL);
  D3D12_CLEAR_VALUE depthClear{};
  depthClear.Format = kDepthFormat;
  depthClear.DepthStencil.Depth = 1.0f;
  hr = device_->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &depthDesc, D3D12_RESOURCE_STATE_DEPTH_WRITE, &depthClear,
                                        OMNI_IID_PPV_ARGS(depth_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateCommittedResource(depth)", hr); return false; }
  device_->CreateDepthStencilView(depth_.Get(), nullptr, dsvHeap_->GetCPUDescriptorHandleForHeapStart());
  return true;
}

void D3D12Renderer::releaseTargets() {
  for (auto& buffer : backBuffers_) buffer.Reset();
  sceneColor_.Reset();
  depth_.Reset();
}

bool D3D12Renderer::resize(int width, int height) {
#if defined(_GAMING_XBOX)
  (void)width;
  (void)height;
  return true;  // the console's output size never changes while the title runs
#else
  width = std::max(1, width);
  height = std::max(1, height);
  if (width == width_ && height == height_) return true;
  waitForGpu();
  releaseTargets();
  width_ = width;
  height_ = height;
  const HRESULT hr = swapChain_->ResizeBuffers(kFrameCount, static_cast<UINT>(width_), static_cast<UINT>(height_), kColorFormat, 0);
  if (FAILED(hr)) return false;
  std::string error;
  return createSwapChainAndTargets(&error);
#endif
}

void D3D12Renderer::suspend() {
  if (suspended_) return;
  waitForGpu();
#if defined(_GAMING_XBOX)
  queue_->SuspendX(0);
#endif
  suspended_ = true;
}

void D3D12Renderer::resume() {
  if (!suspended_) return;
#if defined(_GAMING_XBOX)
  queue_->ResumeX();
#endif
  suspended_ = false;
}

void D3D12Renderer::waitForGpu() {
  const UINT64 value = nextFenceValue_++;
  if (FAILED(queue_->Signal(fence_.Get(), value))) return;
  if (fence_->GetCompletedValue() < value && SUCCEEDED(fence_->SetEventOnCompletion(value, fenceEvent_))) {
    WaitForSingleObjectEx(fenceEvent_, INFINITE, FALSE);
  }
}

// ---- Pipelines -------------------------------------------------------------------------

bool D3D12Renderer::createPipelines(std::string* error) {
  // One root signature for every pass:
  //   0: frame constants (b0)   1: per-draw root constants (b1)   2: one texture (t0)
  D3D12_DESCRIPTOR_RANGE range{};
  range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
  range.NumDescriptors = 1;
  D3D12_ROOT_PARAMETER parameters[3]{};
  parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
  parameters[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
  parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
  parameters[1].Constants.ShaderRegister = 1;
  parameters[1].Constants.Num32BitValues = sizeof(DrawConstants) / 4;
  parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_VERTEX;
  parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
  parameters[2].DescriptorTable.NumDescriptorRanges = 1;
  parameters[2].DescriptorTable.pDescriptorRanges = &range;
  parameters[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

  D3D12_STATIC_SAMPLER_DESC samplers[2]{};
  for (int i = 0; i < 2; ++i) {
    samplers[i].AddressU = samplers[i].AddressV = samplers[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    samplers[i].ComparisonFunc = D3D12_COMPARISON_FUNC_ALWAYS;
    samplers[i].MaxLOD = D3D12_FLOAT32_MAX;
    samplers[i].ShaderRegister = static_cast<UINT>(i);
    samplers[i].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
  }
  samplers[0].Filter = D3D12_FILTER_ANISOTROPIC;  // imagery seen at a slant near the horizon
  samplers[0].MaxAnisotropy = 8;
  samplers[1].Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;

  D3D12_ROOT_SIGNATURE_DESC rootDesc{};
  rootDesc.NumParameters = 3;
  rootDesc.pParameters = parameters;
  rootDesc.NumStaticSamplers = 2;
  rootDesc.pStaticSamplers = samplers;
  rootDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
  ComPtr<ID3DBlob> blob, errors;
  HRESULT hr = D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, blob.GetAddressOf(), errors.GetAddressOf());
  if (FAILED(hr)) { *error = hresultText("D3D12SerializeRootSignature", hr); return false; }
  hr = device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), OMNI_IID_PPV_ARGS(rootSignature_.ReleaseAndGetAddressOf()));
  if (FAILED(hr)) { *error = hresultText("CreateRootSignature", hr); return false; }

  static const D3D12_INPUT_ELEMENT_DESC kGlobeLayout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };
  static const D3D12_INPUT_ELEMENT_DESC kLineLayout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"POSITION", 1, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 28, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"WIDTH", 0, DXGI_FORMAT_R32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
  };
  static const D3D12_INPUT_ELEMENT_DESC kSpriteLayout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"SIZE", 0, DXGI_FORMAT_R32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"ROTATION", 0, DXGI_FORMAT_R32_FLOAT, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
      {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 36, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
  };
  static const D3D12_INPUT_ELEMENT_DESC kUiLayout[] = {
      {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
      {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 16, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
  };

  struct PipelineSpec {
    const char* shader;
    const D3D12_INPUT_ELEMENT_DESC* layout;
    UINT layoutCount;
    bool blend, depthTest, depthWrite, usesDepthTarget;
  };
  const PipelineSpec specs[kPipelineCount] = {
      {"background", nullptr, 0, false, false, false, true},
      {"globe", kGlobeLayout, 2, false, true, true, true},
      {"lines", kLineLayout, 5, true, true, false, true},
      {"sprites", kSpriteLayout, 5, true, false, false, true},
      {"grade", nullptr, 0, false, false, false, false},
      {"ui", kUiLayout, 3, true, false, false, false},
  };

  for (int i = 0; i < kPipelineCount; ++i) {
    const PipelineSpec& spec = specs[i];
    ShaderBytecode vs, ps;
    if (!loadShader(spec.shader, ShaderStage::Vertex, &vs, error) || !loadShader(spec.shader, ShaderStage::Pixel, &ps, error)) return false;

    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = rootSignature_.Get();
    desc.VS = {vs.data, vs.size};
    desc.PS = {ps.data, ps.size};
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.RasterizerState.DepthClipEnable = TRUE;
    D3D12_RENDER_TARGET_BLEND_DESC& target = desc.BlendState.RenderTarget[0];
    target.BlendEnable = spec.blend ? TRUE : FALSE;
    target.SrcBlend = D3D12_BLEND_SRC_ALPHA;
    target.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
    target.BlendOp = D3D12_BLEND_OP_ADD;
    target.SrcBlendAlpha = D3D12_BLEND_ONE;
    target.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
    target.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    target.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.DepthStencilState.DepthEnable = spec.depthTest ? TRUE : FALSE;
    desc.DepthStencilState.DepthWriteMask = spec.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    desc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    desc.InputLayout = {spec.layout, spec.layoutCount};
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = kColorFormat;
    desc.DSVFormat = spec.usesDepthTarget ? kDepthFormat : DXGI_FORMAT_UNKNOWN;
    desc.SampleDesc.Count = 1;
    hr = device_->CreateGraphicsPipelineState(&desc, OMNI_IID_PPV_ARGS(pipelines_[i].ReleaseAndGetAddressOf()));
    if (FAILED(hr)) {
      *error = hresultText((std::string("CreateGraphicsPipelineState(") + spec.shader + ")").c_str(), hr);
      return false;
    }
  }
  return true;
}

// ---- Resources -------------------------------------------------------------------------

D3D12_CPU_DESCRIPTOR_HANDLE D3D12Renderer::srvCpu(UINT index) const {
  D3D12_CPU_DESCRIPTOR_HANDLE handle = srvHeap_->GetCPUDescriptorHandleForHeapStart();
  handle.ptr += static_cast<SIZE_T>(index) * srvSize_;
  return handle;
}

D3D12_GPU_DESCRIPTOR_HANDLE D3D12Renderer::srvGpu(UINT index) const {
  D3D12_GPU_DESCRIPTOR_HANDLE handle = srvHeap_->GetGPUDescriptorHandleForHeapStart();
  handle.ptr += static_cast<UINT64>(index) * srvSize_;
  return handle;
}

UINT D3D12Renderer::allocateSrv() {
  if (!freeSrv_.empty()) {
    const UINT index = freeSrv_.back();
    freeSrv_.pop_back();
    return index;
  }
  return nextSrv_ < kMaxTextures ? nextSrv_++ : UINT32_MAX;
}

TextureId D3D12Renderer::createTexture(int width, int height, const uint8_t* rgba) {
  if (!device_ || width <= 0 || height <= 0) return 0;
  const UINT srvIndex = allocateSrv();
  if (srvIndex == UINT32_MAX) return 0;

  // Imagery tiles get a mip chain: without one, tiles seen at a slant shimmer.
  std::vector<std::vector<uint8_t>> mips;
  mips.emplace_back(rgba, rgba + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
  if (width == height && isPowerOfTwo(width) && width <= 1024) {
    for (int size = width; size > 1; size /= 2) mips.push_back(downsample(mips.back(), size, size));
  }
  const UINT16 mipCount = static_cast<UINT16>(mips.size());

  Texture texture;
  texture.srvIndex = srvIndex;
  const D3D12_HEAP_PROPERTIES defaultHeap = heapProperties(D3D12_HEAP_TYPE_DEFAULT);
  const D3D12_RESOURCE_DESC desc = textureDesc(static_cast<UINT>(width), static_cast<UINT>(height), mipCount, kColorFormat, D3D12_RESOURCE_FLAG_NONE);
  if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                              OMNI_IID_PPV_ARGS(texture.resource.ReleaseAndGetAddressOf())))) {
    freeSrv_.push_back(srvIndex);
    return 0;
  }

  PendingUpload upload;
  upload.destination = texture.resource;
  upload.isTexture = true;
  upload.footprints.resize(mipCount);
  std::vector<UINT> rowCounts(mipCount);
  std::vector<UINT64> rowSizes(mipCount);
  UINT64 totalBytes = 0;
  device_->GetCopyableFootprints(&desc, 0, mipCount, 0, upload.footprints.data(), rowCounts.data(), rowSizes.data(), &totalBytes);
  const D3D12_HEAP_PROPERTIES uploadHeap = heapProperties(D3D12_HEAP_TYPE_UPLOAD);
  const D3D12_RESOURCE_DESC stagingDesc = bufferDesc(totalBytes);
  void* mapped = nullptr;
  if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &stagingDesc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                              OMNI_IID_PPV_ARGS(upload.staging.ReleaseAndGetAddressOf()))) ||
      FAILED(upload.staging->Map(0, nullptr, &mapped))) {
    freeSrv_.push_back(srvIndex);
    return 0;
  }
  for (UINT16 m = 0; m < mipCount; ++m) {
    const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& fp = upload.footprints[m];
    const size_t sourceRow = static_cast<size_t>(fp.Footprint.Width) * 4;
    for (UINT y = 0; y < rowCounts[m]; ++y) {
      std::memcpy(static_cast<uint8_t*>(mapped) + fp.Offset + static_cast<size_t>(y) * fp.Footprint.RowPitch,
                  mips[m].data() + static_cast<size_t>(y) * sourceRow, sourceRow);
    }
  }
  upload.staging->Unmap(0, nullptr);
  pendingUploads_.push_back(std::move(upload));

  device_->CreateShaderResourceView(texture.resource.Get(), nullptr, srvCpu(srvIndex));
  const TextureId id = nextId_++;
  textures_.emplace(id, std::move(texture));
  return id;
}

void D3D12Renderer::destroyTexture(TextureId id) {
  const auto found = textures_.find(id);
  if (found == textures_.end()) return;
  // The GPU may still be drawing with it: keep it alive until that work is done.
  retired_.push_back({found->second.resource, found->second.srvIndex, nextFenceValue_});
  textures_.erase(found);
}

MeshId D3D12Renderer::createMesh(const GlobeVertex* vertices, size_t vertexCount, const uint16_t* indices, size_t indexCount) {
  if (!device_ || vertexCount == 0 || indexCount == 0) return 0;
  const UINT64 vertexBytes = vertexCount * sizeof(GlobeVertex);
  const UINT64 indexOffset = (vertexBytes + 3) & ~3ull;
  const UINT64 indexBytes = indexCount * sizeof(uint16_t);
  const UINT64 totalBytes = indexOffset + indexBytes;

  Mesh mesh;
  const D3D12_HEAP_PROPERTIES defaultHeap = heapProperties(D3D12_HEAP_TYPE_DEFAULT);
  const D3D12_RESOURCE_DESC desc = bufferDesc(totalBytes);
  if (FAILED(device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                              OMNI_IID_PPV_ARGS(mesh.buffer.ReleaseAndGetAddressOf())))) {
    return 0;
  }
  PendingUpload upload;
  upload.destination = mesh.buffer;
  upload.bytes = totalBytes;
  const D3D12_HEAP_PROPERTIES uploadHeap = heapProperties(D3D12_HEAP_TYPE_UPLOAD);
  void* mapped = nullptr;
  if (FAILED(device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                              OMNI_IID_PPV_ARGS(upload.staging.ReleaseAndGetAddressOf()))) ||
      FAILED(upload.staging->Map(0, nullptr, &mapped))) {
    return 0;
  }
  std::memcpy(mapped, vertices, static_cast<size_t>(vertexBytes));
  std::memcpy(static_cast<uint8_t*>(mapped) + indexOffset, indices, static_cast<size_t>(indexBytes));
  upload.staging->Unmap(0, nullptr);
  pendingUploads_.push_back(std::move(upload));

  const D3D12_GPU_VIRTUAL_ADDRESS address = mesh.buffer->GetGPUVirtualAddress();
  mesh.vertexView = {address, static_cast<UINT>(vertexBytes), sizeof(GlobeVertex)};
  mesh.indexView = {address + indexOffset, static_cast<UINT>(indexBytes), DXGI_FORMAT_R16_UINT};
  mesh.indexCount = static_cast<UINT>(indexCount);
  const MeshId id = nextId_++;
  meshes_.emplace(id, std::move(mesh));
  return id;
}

void D3D12Renderer::destroyMesh(MeshId id) {
  const auto found = meshes_.find(id);
  if (found == meshes_.end()) return;
  retired_.push_back({found->second.buffer, UINT32_MAX, nextFenceValue_});
  meshes_.erase(found);
}

void D3D12Renderer::transition(ID3D12Resource* resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition.pResource = resource;
  barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
  barrier.Transition.StateBefore = before;
  barrier.Transition.StateAfter = after;
  list_->ResourceBarrier(1, &barrier);
}

/** Copy everything created since the last frame from its staging buffer to GPU memory. */
void D3D12Renderer::flushUploads() {
  for (PendingUpload& upload : pendingUploads_) {
    if (upload.isTexture) {
      for (UINT m = 0; m < upload.footprints.size(); ++m) {
        D3D12_TEXTURE_COPY_LOCATION source{};
        source.pResource = upload.staging.Get();
        source.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        source.PlacedFootprint = upload.footprints[m];
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource = upload.destination.Get();
        destination.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        destination.SubresourceIndex = m;
        list_->CopyTextureRegion(&destination, 0, 0, 0, &source, nullptr);
      }
      transition(upload.destination.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
    } else {
      list_->CopyBufferRegion(upload.destination.Get(), 0, upload.staging.Get(), 0, upload.bytes);
      transition(upload.destination.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                 D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER | D3D12_RESOURCE_STATE_INDEX_BUFFER);
    }
    // The staging buffer must outlive the copy.
    retired_.push_back({upload.staging, UINT32_MAX, nextFenceValue_});
  }
  pendingUploads_.clear();
}

void D3D12Renderer::collectGarbage() {
  const UINT64 completed = fence_->GetCompletedValue();
  while (!retired_.empty() && retired_.front().fenceValue <= completed) {
    if (retired_.front().srvIndex != UINT32_MAX) freeSrv_.push_back(retired_.front().srvIndex);
    retired_.pop_front();
  }
}

D3D12Renderer::RingAllocation D3D12Renderer::allocateRing(UINT64 bytes, UINT64 alignment) {
  FrameResources& frame = frames_[frameIndex_];
  const UINT64 offset = (frame.ringUsed + alignment - 1) & ~(alignment - 1);
  if (offset + bytes > kRingBytes) return {};
  frame.ringUsed = offset + bytes;
  return {frame.ringCpu + offset, frame.ringGpu + offset};
}

ID3D12Resource* D3D12Renderer::backBuffer() const {
  return backBuffers_[frameIndex_].Get();
}

// ---- Frame -----------------------------------------------------------------------------

void D3D12Renderer::render(const FrameScene& scene) {
  if (!device_ || suspended_) return;

#if defined(_GAMING_XBOX)
  // Wait for the start of the next frame interval; the token ties this frame's
  // presentation to it.
  framePipelineToken_ = D3D12XBOX_FRAME_PIPELINE_TOKEN_NULL;
  if (FAILED(device_->WaitFrameEventX(D3D12XBOX_FRAME_EVENT_ORIGIN, INFINITE, nullptr, D3D12XBOX_WAIT_FRAME_EVENT_FLAG_NONE, &framePipelineToken_))) return;
#endif

  FrameResources& frame = frames_[frameIndex_];
  // Do not get more than kFrameCount frames ahead of the GPU.
  if (fence_->GetCompletedValue() < frame.fenceValue && SUCCEEDED(fence_->SetEventOnCompletion(frame.fenceValue, fenceEvent_))) {
    WaitForSingleObjectEx(fenceEvent_, INFINITE, FALSE);
  }
  collectGarbage();
  frame.ringUsed = 0;
  frame.allocator->Reset();
  list_->Reset(frame.allocator.Get(), nullptr);

  flushUploads();

  ID3D12DescriptorHeap* heaps[] = {srvHeap_.Get()};
  list_->SetDescriptorHeaps(1, heaps);
  list_->SetGraphicsRootSignature(rootSignature_.Get());

  // Frame constants.
  FrameConstants constants{};
  std::memcpy(constants.viewProj, scene.viewProj, sizeof(constants.viewProj));
  const auto copy3 = [](float* out, const Vec3f& v) { out[0] = v.x; out[1] = v.y; out[2] = v.z; };
  copy3(constants.camRight, scene.camRight);
  copy3(constants.camUp, scene.camUp);
  copy3(constants.camForward, scene.camForward);
  copy3(constants.eyeEcef, scene.eyeEcef);
  constants.tanHalfFovY = scene.tanHalfFovY;
  constants.aspect = scene.aspect;
  constants.atmosphereStrength = scene.atmosphereStrength;
  constants.styleTime = scene.styleTime;
  constants.style = static_cast<int32_t>(scene.style);
  const auto color3 = [](float* out, Color c) { out[0] = c.r / 255.0f; out[1] = c.g / 255.0f; out[2] = c.b / 255.0f; };
  color3(constants.spaceColor, scene.spaceColor);
  color3(constants.atmosphereColor, scene.atmosphereColor);
  constants.viewport[0] = static_cast<float>(width_);
  constants.viewport[1] = static_cast<float>(height_);
  const RingAllocation constantsAt = allocateRing(sizeof(FrameConstants), D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT);
  if (!constantsAt.cpu) return;
  std::memcpy(constantsAt.cpu, &constants, sizeof(constants));
  list_->SetGraphicsRootConstantBufferView(0, constantsAt.gpu);

  const D3D12_VIEWPORT viewport{0.0f, 0.0f, static_cast<float>(width_), static_cast<float>(height_), 0.0f, 1.0f};
  const D3D12_RECT scissor{0, 0, width_, height_};
  list_->RSSetViewports(1, &viewport);
  list_->RSSetScissorRects(1, &scissor);
  list_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

  D3D12_CPU_DESCRIPTOR_HANDLE sceneRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
  sceneRtv.ptr += static_cast<SIZE_T>(kFrameCount) * rtvSize_;
  const D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
  list_->OMSetRenderTargets(1, &sceneRtv, FALSE, &dsv);
  list_->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);

  // 1. Background (covers every pixel, so the colour target needs no clear).
  list_->SetPipelineState(pipelines_[kBackground].Get());
  list_->DrawInstanced(3, 1, 0, 0);

  // 2. Globe tiles.
  list_->SetPipelineState(pipelines_[kGlobe].Get());
  for (const TileDraw& draw : scene.tiles) {
    const auto mesh = meshes_.find(draw.mesh);
    const auto texture = textures_.find(draw.texture);
    if (mesh == meshes_.end() || texture == textures_.end()) continue;
    DrawConstants perDraw{};
    perDraw.tileOrigin[0] = draw.originRelEye.x;
    perDraw.tileOrigin[1] = draw.originRelEye.y;
    perDraw.tileOrigin[2] = draw.originRelEye.z;
    perDraw.uvScale = draw.uvScale;
    perDraw.uvOffset[0] = draw.uvOffsetU;
    perDraw.uvOffset[1] = draw.uvOffsetV;
    list_->SetGraphicsRoot32BitConstants(1, sizeof(DrawConstants) / 4, &perDraw, 0);
    list_->SetGraphicsRootDescriptorTable(2, srvGpu(texture->second.srvIndex));
    list_->IASetVertexBuffers(0, 1, &mesh->second.vertexView);
    list_->IASetIndexBuffer(&mesh->second.indexView);
    list_->DrawIndexedInstanced(mesh->second.indexCount, 1, 0, 0, 0);
  }

  // 3. Lines: one instance per segment.
  size_t segmentCount = 0;
  for (const LineStrip& strip : scene.lineStrips) segmentCount += strip.count > 1 ? strip.count - 1 : 0;
  if (segmentCount > 0) {
    const RingAllocation at = allocateRing(segmentCount * sizeof(LineInstance), 4);
    if (at.cpu) {
      LineInstance* out = reinterpret_cast<LineInstance*>(at.cpu);
      for (const LineStrip& strip : scene.lineStrips) {
        for (uint32_t i = 0; i + 1 < strip.count; ++i) {
          const LineVertex& a = scene.lineVertices[strip.first + i];
          const LineVertex& b = scene.lineVertices[strip.first + i + 1];
          *out++ = {{a.posRelEye.x, a.posRelEye.y, a.posRelEye.z}, {b.posRelEye.x, b.posRelEye.y, b.posRelEye.z},
                    a.color.packed(), b.color.packed(), strip.widthPx};
        }
      }
      const D3D12_VERTEX_BUFFER_VIEW view{at.gpu, static_cast<UINT>(segmentCount * sizeof(LineInstance)), sizeof(LineInstance)};
      list_->SetPipelineState(pipelines_[kLines].Get());
      list_->IASetVertexBuffers(0, 1, &view);
      list_->DrawInstanced(6, static_cast<UINT>(segmentCount), 0, 0);
    }
  }

  // 4. Sprites: one instance each, expanded to a quad in the vertex shader.
  const auto atlas = textures_.find(scene.atlas);
  if (!scene.sprites.empty() && atlas != textures_.end()) {
    const RingAllocation at = allocateRing(scene.sprites.size() * sizeof(SpriteInstance), 4);
    if (at.cpu) {
      SpriteInstance* out = reinterpret_cast<SpriteInstance*>(at.cpu);
      for (const Sprite& s : scene.sprites) {
        *out++ = {{s.posRelEye.x, s.posRelEye.y, s.posRelEye.z}, s.sizePx, s.rotation, {s.u0, s.v0, s.u1, s.v1}, s.color.packed()};
      }
      const D3D12_VERTEX_BUFFER_VIEW view{at.gpu, static_cast<UINT>(scene.sprites.size() * sizeof(SpriteInstance)), sizeof(SpriteInstance)};
      list_->SetPipelineState(pipelines_[kSprites].Get());
      list_->SetGraphicsRootDescriptorTable(2, srvGpu(atlas->second.srvIndex));
      list_->IASetVertexBuffers(0, 1, &view);
      list_->DrawInstanced(6, static_cast<UINT>(scene.sprites.size()), 0, 0);
    }
  }

  // 5. Visual style: scene colour -> back buffer.
  transition(sceneColor_.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
  transition(backBuffer(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
  D3D12_CPU_DESCRIPTOR_HANDLE backRtv = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
  backRtv.ptr += static_cast<SIZE_T>(frameIndex_) * rtvSize_;
  list_->OMSetRenderTargets(1, &backRtv, FALSE, nullptr);
  list_->SetPipelineState(pipelines_[kGrade].Get());
  list_->SetGraphicsRootDescriptorTable(2, srvGpu(0));
  list_->DrawInstanced(3, 1, 0, 0);

  // 6. UI.
  if (!scene.uiIndices.empty() && atlas != textures_.end()) {
    const UINT64 vertexBytes = scene.uiVertices.size() * sizeof(UiVertex);
    const UINT64 indexBytes = scene.uiIndices.size() * sizeof(uint32_t);
    const RingAllocation vertices = allocateRing(vertexBytes, 4);
    const RingAllocation indices = allocateRing(indexBytes, 4);
    if (vertices.cpu && indices.cpu) {
      std::memcpy(vertices.cpu, scene.uiVertices.data(), static_cast<size_t>(vertexBytes));
      std::memcpy(indices.cpu, scene.uiIndices.data(), static_cast<size_t>(indexBytes));
      const D3D12_VERTEX_BUFFER_VIEW vertexView{vertices.gpu, static_cast<UINT>(vertexBytes), sizeof(UiVertex)};
      const D3D12_INDEX_BUFFER_VIEW indexView{indices.gpu, static_cast<UINT>(indexBytes), DXGI_FORMAT_R32_UINT};
      list_->SetPipelineState(pipelines_[kUi].Get());
      list_->SetGraphicsRootDescriptorTable(2, srvGpu(atlas->second.srvIndex));
      list_->IASetVertexBuffers(0, 1, &vertexView);
      list_->IASetIndexBuffer(&indexView);
      list_->DrawIndexedInstanced(static_cast<UINT>(scene.uiIndices.size()), 1, 0, 0, 0);
    }
  }

  transition(backBuffer(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
  transition(sceneColor_.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
  list_->Close();
  ID3D12CommandList* lists[] = {list_.Get()};
  queue_->ExecuteCommandLists(1, lists);

#if defined(_GAMING_XBOX)
  D3D12XBOX_PRESENT_PLANE_PARAMETERS plane{};
  plane.Token = framePipelineToken_;
  plane.ResourceCount = 1;
  plane.ppResources = backBuffers_[frameIndex_].GetAddressOf();
  queue_->PresentX(1, &plane, nullptr);
#else
  swapChain_->Present(1, 0);
#endif

  frame.fenceValue = nextFenceValue_++;
  queue_->Signal(fence_.Get(), frame.fenceValue);
#if defined(_GAMING_XBOX)
  frameIndex_ = (frameIndex_ + 1) % kFrameCount;
#else
  frameIndex_ = swapChain_->GetCurrentBackBufferIndex();
#endif
}

}  // namespace omni
