#include "live_presenter/audience.h"

namespace cloneface {

void Audience::follow(int viewers, int arrivals, double now) {
  if (arrivals != arrivals_) arrived_at_ = now;
  arrivals_ = arrivals;
  if (viewers == 0) entered_ = false;
  looking_ = viewers > 0 && (entered_ || now - arrived_at_ < kDoor);
  if (looking_) looked_at_ = now;
  needed_ = looking_ || (needed_ && now - looked_at_ < kLinger);
}

}  // namespace cloneface
