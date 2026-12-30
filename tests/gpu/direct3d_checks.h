// Microsoft's own checks of how a program uses Direct3D 12. They need Windows itself,
// with its optional feature "Graphics Tools"; Wine does not have them.
#pragma once
#ifdef _WIN32
#include "gpu/library.h"
#include <cstdio>
#include <vector>
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_4.h>

class Direct3DChecks {
public:
    // To be made before anything else uses Direct3D. There is only one device for each GPU
    // in a program, so the checks also see what the renderers do.
    Direct3DChecks() {
        auto debug = reinterpret_cast<PFN_D3D12_GET_DEBUG_INTERFACE>(gesso::gpu::find_function("d3d12.dll", "D3D12GetDebugInterface"));
        auto create = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(gesso::gpu::find_function("d3d12.dll", "D3D12CreateDevice"));
        auto factory = reinterpret_cast<HRESULT(WINAPI *)(UINT, REFIID, void **)>(gesso::gpu::find_function("dxgi.dll", "CreateDXGIFactory2"));
        ID3D12Debug *layer = nullptr;
        if (debug(__uuidof(ID3D12Debug), reinterpret_cast<void **>(&layer)) < 0) return;
        layer->EnableDebugLayer();
        IDXGIFactory4 *gpus = nullptr;
        if (factory(0, __uuidof(IDXGIFactory4), reinterpret_cast<void **>(&gpus)) < 0) return;
        IDXGIAdapter1 *gpu = nullptr;
        for (UINT i = 0; gpus->EnumAdapters1(i, &gpu) >= 0; i++) {
            ID3D12Device *device = nullptr;
            ID3D12InfoQueue *messages = nullptr;
            if (create(gpu, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), reinterpret_cast<void **>(&device)) < 0) continue;
            if (device->QueryInterface(__uuidof(ID3D12InfoQueue), reinterpret_cast<void **>(&messages)) >= 0) queues_.push_back(messages);
        }
    }

    // Prints all complaints and returns their number.
    int report() {
        std::printf(queues_.empty() ? "Microsoft's checks are not installed\n" : "Microsoft's checks are on\n");
        int count = 0;
        for (ID3D12InfoQueue *queue : queues_)
            for (UINT64 i = 0; i < queue->GetNumStoredMessages(); i++) {
                SIZE_T size = 0;
                queue->GetMessage(i, nullptr, &size);
                std::vector<std::max_align_t> memory(size / sizeof(std::max_align_t) + 1);
                auto *message = reinterpret_cast<D3D12_MESSAGE *>(memory.data());
                if (queue->GetMessage(i, message, &size) < 0 || message->Severity > D3D12_MESSAGE_SEVERITY_WARNING) continue;
                if (message->ID == D3D12_MESSAGE_ID_CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE) continue; // only about speed
                std::printf("FAILED: %s\n", message->pDescription);
                count++;
            }
        return count;
    }

private:
    std::vector<ID3D12InfoQueue *> queues_; // they and their devices stay until the end
};
#endif
