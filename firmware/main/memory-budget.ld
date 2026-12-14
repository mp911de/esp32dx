budget_internal_free_low = ORIGIN(sram_low) + LENGTH(sram_low) - _heap_start;
budget_internal_free_high = ORIGIN(sram_high) + LENGTH(sram_high) - _heap_start_high;
ASSERT(budget_internal_free_low + budget_internal_free_high >= budget_internal_bytes + budget_internal_margin,
       "internal RAM: the counted internal-only allocations and their margin exceed the free DIRAM")
ASSERT(budget_internal_free_high >= budget_internal_largest,
       "internal RAM: the largest internal-only allocation exceeds the largest free DIRAM span")
