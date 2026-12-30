build_lib(
  LIBNAME aomdvmp
  SOURCE_FILES
    helper/aomdvmp-helper.cc
    model/aomdvmp-dpd.cc
    model/aomdvmp-id-cache.cc
    model/aomdvmp-neighbor.cc
    model/aomdvmp-packet.cc
    model/aomdvmp-routing-protocol.cc
    model/aomdvmp-rqueue.cc
    model/aomdvmp-rtable.cc
  HEADER_FILES
    helper/aomdvmp-helper.h
    model/aomdvmp-dpd.h
    model/aomdvmp-id-cache.h
    model/aomdvmp-neighbor.h
    model/aomdvmp-packet.h
    model/aomdvmp-routing-protocol.h
    model/aomdvmp-rqueue.h
    model/aomdvmp-rtable.h
  LIBRARIES_TO_LINK ${libinternet}
                    ${libwifi}
                    ${libmobility}
)
