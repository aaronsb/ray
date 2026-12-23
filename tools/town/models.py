"""All models of the town by name. Houses of one kind differ in their colors."""
from buildings import barn, cottage, fountain, gabled, goal, market, mast, shed, shops, square_lamp, stand, tall, terrace, town_hall, uplight, villa, windmill
from cathedral import cathedral

MODELS = {"cottage-a": cottage, "cottage-b": lambda: cottage("plaster-rose", "tiles-brown"), "cottage-c": lambda: cottage("plaster-ochre", "slate"),
          "gabled-a": gabled, "gabled-b": lambda: gabled("plaster-white", "tiles-brown"), "gabled-c": lambda: gabled("plaster-green", "tiles"),
          "tall-a": tall, "tall-b": lambda: tall("plaster-white", "tiles"), "tall-c": lambda: tall("plaster-ochre", "slate"),
          "villa-a": villa, "villa-b": lambda: villa("plaster-rose", "tiles"), "shed": shed, "barn": barn,
          "market": market, "town-hall": town_hall, "fountain": fountain, "windmill": windmill, "stand": stand, "mast": mast, "goal": goal, "square-lamp": square_lamp, "uplight": uplight, "cathedral": cathedral}

# Rows for a level street, and for some that rise or fall. A step is what one
# house stands above the next.
for k in range(-3, 4):
    MODELS[f"shops-{k + 3}"] = lambda step=.33 * k: shops(step)
    MODELS[f"terrace-{k + 3}"] = lambda step=.28 * k: terrace(step)
