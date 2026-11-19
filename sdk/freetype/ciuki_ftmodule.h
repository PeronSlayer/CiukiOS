/* SPDX-License-Identifier: MIT
 * Deliberately no cache, bitmap-format, CFF or colour modules. fx-browser2:
 * the gzip code (src/gzip) is linked for WOFF; it is not a module. */
FT_USE_MODULE(FT_Driver_ClassRec, tt_driver_class)
FT_USE_MODULE(FT_Module_Class, sfnt_module_class)
FT_USE_MODULE(FT_Renderer_Class, ft_smooth_renderer_class)
FT_USE_MODULE(FT_Module_Class, autofit_module_class)
