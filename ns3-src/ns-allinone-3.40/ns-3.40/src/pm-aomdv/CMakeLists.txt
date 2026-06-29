build_lib(
  LIBNAME pm-aomdv
  SOURCE_FILES
    model/pm-aomdv-routing-protocol.cc
    helper/pm-aomdv-helper.cc
  HEADER_FILES
    model/pm-aomdv-routing-protocol.h
    helper/pm-aomdv-helper.h
  LIBRARIES_TO_LINK
    ${libaomdv}
    ${libinternet}
    ${libwifi}
)
