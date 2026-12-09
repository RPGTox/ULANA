// One shared Direct3D 11 device (BGRA, for DirectComposition) used by the overlay and the
// settings window.
#pragma once

#include <d3d11.h>

namespace ulana::win32 {

class D3dDevice {
 public:
  ~D3dDevice();
  bool create();
  ID3D11Device* device() const { return device_; }
  ID3D11DeviceContext* context() const { return context_; }

 private:
  ID3D11Device* device_ = nullptr;
  ID3D11DeviceContext* context_ = nullptr;
};

}  // namespace ulana::win32
