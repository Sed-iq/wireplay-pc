#include "platform/linux/uinput_common.h"

#include <linux/uinput.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstring>

namespace wp::lnx {

std::string uinputProblem() {
  struct stat st;
  if (stat("/dev/uinput", &st) != 0) {
    return "/dev/uinput does not exist (the uinput kernel module is not loaded)";
  }
  int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    const int e = errno;
    if (e == EACCES || e == EPERM)
      return "No permission to open /dev/uinput";
    return std::string("Cannot open /dev/uinput: ") + std::strerror(e);
  }
  close(fd);
  return std::string();
}

std::string uinputFixHint() {
  return "Install the udev rule shipped in packaging/linux and reload udev:\n"
         "  sudo cp 60-wireplay-uinput.rules /etc/udev/rules.d/\n"
         "  sudo modprobe uinput\n"
         "  sudo udevadm control --reload && sudo udevadm trigger\n"
         "then log out and back in (or add yourself to the 'input' group).";
}

bool UinputDevice::create(const UinputSpec& spec, std::string* err) {
  destroy();
  int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    if (err) *err = uinputProblem();
    return false;
  }
  auto fail = [&](const char* what) {
    if (err) *err = std::string(what) + ": " + std::strerror(errno);
    close(fd);
    return false;
  };

  if (!spec.keys.empty()) {
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) < 0) return fail("UI_SET_EVBIT EV_KEY");
    for (uint16_t k : spec.keys)
      if (ioctl(fd, UI_SET_KEYBIT, k) < 0) return fail("UI_SET_KEYBIT");
  }
  if (!spec.rels.empty()) {
    if (ioctl(fd, UI_SET_EVBIT, EV_REL) < 0) return fail("UI_SET_EVBIT EV_REL");
    for (uint16_t r : spec.rels)
      if (ioctl(fd, UI_SET_RELBIT, r) < 0) return fail("UI_SET_RELBIT");
  }
  if (!spec.abs.empty()) {
    if (ioctl(fd, UI_SET_EVBIT, EV_ABS) < 0) return fail("UI_SET_EVBIT EV_ABS");
    for (const AbsAxisSpec& a : spec.abs) {
      if (ioctl(fd, UI_SET_ABSBIT, a.code) < 0) return fail("UI_SET_ABSBIT");
      uinput_abs_setup s;
      std::memset(&s, 0, sizeof(s));
      s.code = a.code;
      s.absinfo.minimum = a.min;
      s.absinfo.maximum = a.max;
      s.absinfo.fuzz = a.fuzz;
      s.absinfo.flat = a.flat;
      s.absinfo.resolution = a.resolution;
      s.absinfo.value = a.value;
      if (ioctl(fd, UI_ABS_SETUP, &s) < 0) return fail("UI_ABS_SETUP");
    }
  }
  if (!spec.mscs.empty()) {
    if (ioctl(fd, UI_SET_EVBIT, EV_MSC) < 0) return fail("UI_SET_EVBIT EV_MSC");
    for (uint16_t m : spec.mscs)
      if (ioctl(fd, UI_SET_MSCBIT, m) < 0) return fail("UI_SET_MSCBIT");
  }
  if (!spec.ffbits.empty()) {
    if (ioctl(fd, UI_SET_EVBIT, EV_FF) < 0) return fail("UI_SET_EVBIT EV_FF");
    for (uint16_t f : spec.ffbits)
      if (ioctl(fd, UI_SET_FFBIT, f) < 0) return fail("UI_SET_FFBIT");
  }
  for (uint16_t p : spec.props)
    if (ioctl(fd, UI_SET_PROPBIT, p) < 0) return fail("UI_SET_PROPBIT");
  if (!spec.phys.empty()) ioctl(fd, UI_SET_PHYS, spec.phys.c_str());

  uinput_setup us;
  std::memset(&us, 0, sizeof(us));
  us.id.bustype = spec.bustype;
  us.id.vendor = spec.vendor;
  us.id.product = spec.product;
  us.id.version = spec.version;
  std::strncpy(us.name, spec.name.c_str(), UINPUT_MAX_NAME_SIZE - 1);
  us.ff_effects_max = spec.ffEffectsMax;
  if (ioctl(fd, UI_DEV_SETUP, &us) < 0) return fail("UI_DEV_SETUP");
  if (ioctl(fd, UI_DEV_CREATE) < 0) return fail("UI_DEV_CREATE");

  char sys[64] = {0};
  if (ioctl(fd, UI_GET_SYSNAME(sizeof(sys) - 1), sys) >= 0) sysName_ = sys;
  fd_ = fd;
  return true;
}

void UinputDevice::destroy() {
  if (fd_ < 0) return;
  ioctl(fd_, UI_DEV_DESTROY);
  close(fd_);
  fd_ = -1;
  sysName_.clear();
  batch_.clear();
}

std::string UinputDevice::eventNode() const {
  if (sysName_.empty()) return std::string();
  const std::string dir = "/sys/devices/virtual/input/" + sysName_;
  DIR* d = opendir(dir.c_str());
  if (!d) return std::string();
  std::string node;
  while (dirent* e = readdir(d)) {
    if (std::strncmp(e->d_name, "event", 5) == 0) {
      node = std::string("/dev/input/") + e->d_name;
      break;
    }
  }
  closedir(d);
  return node;
}

void UinputDevice::emit(uint16_t type, uint16_t code, int32_t value) {
  input_event ev;
  std::memset(&ev, 0, sizeof(ev));
  ev.type = type;
  ev.code = code;
  ev.value = value;
  batch_.push_back(ev);
}

bool UinputDevice::flush() {
  if (fd_ < 0) {
    batch_.clear();
    return false;
  }
  if (batch_.empty()) return true;
  emit(EV_SYN, SYN_REPORT, 0);
  const size_t bytes = batch_.size() * sizeof(input_event);
  ssize_t n;
  do {
    n = write(fd_, batch_.data(), bytes);
  } while (n < 0 && errno == EINTR);
  batch_.clear();
  return n == static_cast<ssize_t>(bytes);
}

}  // namespace wp::lnx
