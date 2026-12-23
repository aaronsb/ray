"""All models of the town by name. Houses of one kind differ in their colors."""
from buildings import barn, cottage, fountain, gabled, goal, market, mast, shed, shops, stand, tall, terrace, town_hall, villa, windmill
from cathedral import cathedral

MODELS = {"cottage-a": cottage, "cottage-b": lambda: cottage("plaster-rose", "tiles-brown"), "cottage-c": lambda: cottage("plaster-ochre", "slate"),
          "gabled-a": gabled, "gabled-b": lambda: gabled("plaster-white", "tiles-brown"), "gabled-c": lambda: gabled("plaster-green", "tiles"),
          "tall-a": tall, "tall-b": lambda: tall("plaster-white", "tiles"), "tall-c": lambda: tall("plaster-ochre", "slate"),
          "villa-a": villa, "villa-b": lambda: villa("plaster-rose", "tiles"), "shops": shops, "terrace": terrace, "shed": shed, "barn": barn,
          "market": market, "town-hall": town_hall, "fountain": fountain, "windmill": windmill, "stand": stand, "mast": mast, "goal": goal, "cathedral": cathedral}
