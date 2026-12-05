// In-memory backends for tests and for running without OS devices.
#include "platform/mouse.h"
#include "platform/virtual_pad.h"

namespace wp {

namespace {

class NullPad : public IVirtualPad {
 public:
  explicit NullPad(PadType t) : type_(t) {}
  PadType type() const override { return type_; }
  std::string deviceName() const override {
    return type_ == PadType::DS4 ? "Null DualShock 4" : "Null Xbox 360";
  }
  bool submit(const PadState& s) override {
    last_ = s;
    return true;
  }

 private:
  PadType type_;
  PadState last_;
};

class NullPadBackend : public IPadBackend {
 public:
  BackendInfo probe() override {
    BackendInfo i;
    i.name = "null";
    return i;
  }
  std::unique_ptr<IVirtualPad> create(PadType type, int, PadFeedback, std::string*) override {
    return std::make_unique<NullPad>(type);
  }
};

class NullMouse : public IMouse {
 public:
  bool ensureReady(std::string*) override { return true; }
  void moveRelative(int, int) override {}
  void moveAbsolute(uint16_t, uint16_t, const Rect&, const Rect&) override {}
  void wheel(int) override {}
  void setButtons(uint8_t) override {}
  void shutdown() override {}
};

}  // namespace

std::unique_ptr<IPadBackend> createNullPadBackend() { return std::make_unique<NullPadBackend>(); }
std::unique_ptr<IMouse> createNullMouse() { return std::make_unique<NullMouse>(); }

}  // namespace wp
