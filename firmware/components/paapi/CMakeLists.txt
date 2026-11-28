# Component ESP-IDF cho lõi PAAPI (C thuần, không phụ thuộc ESP-IDF).
idf_component_register(
    SRCS
        "src/paapi_types.c"
        "src/plant_profiles.c"
        "src/moisture_math.c"
        "src/moisture_predictor.c"
        "src/irrigation_decision.c"
        "src/irrigation_controller.c"
    INCLUDE_DIRS "include"
)
