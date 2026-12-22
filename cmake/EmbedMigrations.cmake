# Incorpora gli script SQL nell'eseguibile: lo schema non puo' risultare
# disallineato rispetto al codice installato.
function(im_embed_migrations output)
  file(GLOB files CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/database/migrations/*.sql")
  list(SORT files)
  set(body "")
  foreach(file IN LISTS files)
    file(READ "${file}" sql)
    get_filename_component(name "${file}" NAME)
    string(APPEND body "    {\"${name}\", R\"IMSQL(${sql})IMSQL\"},\n")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
  endforeach()
  file(CONFIGURE OUTPUT "${output}" @ONLY CONTENT
"// Generato da CMake a partire da database/migrations. Non modificare.
#pragma once
#include <iterator>
namespace im::generated {
struct Migration { const char* name; const char* sql; };
inline constexpr Migration kMigrations[] = {
@body@};
}  // namespace im::generated
")
endfunction()
