ASSERT(_rtc_text_start == _rtc_text_end,
       "BART: the memory protection for Translations needs an empty RTC code section")
ASSERT(_rodata_reserved_end <= 0x4a000000,
       "BART: the firmware reaches the window of the Translations")
