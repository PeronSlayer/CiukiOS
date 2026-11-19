void free_heap_bits( struct gdi_image_bits *bits )
{
    free( bits->ptr );
}
