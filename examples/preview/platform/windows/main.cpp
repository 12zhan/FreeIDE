#include <huxerui/app.h>

#include "cli.h"

int main(int argc, char* argv[]) {
  if (const auto code = folio::RunCliIfRequested(argc, argv)) {
    return *code;
  }
  return huxerui::RunApplication();
}
